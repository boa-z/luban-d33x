/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#include "aicimagehandler.h"

#include <QFile>
#include <QImage>
#include <QDebug>
#include <unistd.h>
#include <cstring>
#include <cstdlib>
#include <sys/utsname.h>
#include <dma_allocator.h>
#include <mpp_decoder.h>
#ifdef AIC_MPP_GE
#include <mpp_ge.h>
#endif
#include <frame_allocator.h>

/* Set to 1 to enable verbose debug output */
#define AICIMAGE_DEBUG_ENABLE 0
#if AICIMAGE_DEBUG_ENABLE
#define aicimage_debug qDebug
#else
#define aicimage_debug(fmt, ...) ((void)0)
#endif

#define JPEG_SOI  0xFFD8  /* full u16 marker value (0xFF, 0xD8) */
#define JPEG_SOF0 0xC0    /* marker byte value (the byte after 0xFF) */
#define ALIGN_8B(x) (((x) + (7)) & ~(7))

static bool isJpeg(const QByteArray &h)
{
    if (h.size() < 2)
        return false;
    quint16 soi = ((quint8)h[0] << 8) | (quint8)h[1];
    return soi == JPEG_SOI;
}

static bool isPng(const QByteArray &h)
{
    return h.size() >= 8
        && (quint8)h[0] == 0x89 && (quint8)h[1] == 0x50
        && (quint8)h[2] == 0x4E && (quint8)h[3] == 0x47
        && (quint8)h[4] == 0x0D && (quint8)h[5] == 0x0A
        && (quint8)h[6] == 0x1A && (quint8)h[7] == 0x0A;
}

enum ImageType { TypeNone, TypeJpeg, TypePng };

static ImageType detectType(QIODevice *device)
{
    QByteArray h = device->peek(8);
    if (isJpeg(h)) return TypeJpeg;
    if (isPng(h))  return TypePng;
    return TypeNone;
}

static enum mpp_codec_type codecForType(ImageType t)
{
    if (t == TypeJpeg) return MPP_CODEC_VIDEO_DECODER_MJPEG;
    if (t == TypePng)  return MPP_CODEC_VIDEO_DECODER_PNG;
    return (enum mpp_codec_type)0;
}

static bool checkHardware()
{
    //TODO: Check for HW support
    return true;
}

// Kernel major version of the running system (e.g. "6.6.66" -> 6).
// Runtime probe via uname(): this plugin is shared across several SDK
// generations, and the MJPEG decoder capabilities depend on the kernel
// (on Linux 6.x it outputs RGB888 directly, on 5.10 it outputs YUV).
static int kernelMajorVersion()
{
    static int major = -1;
    if (major < 0) {
        struct utsname uts;
        major = (uname(&uts) == 0) ? atoi(uts.release) : 0;
    }
    return major;
}

// --- JPEG header parser: find SOF marker to get dimensions and YUV format ---

static enum mpp_pixel_format detectJpegYuvFormat(const uchar *sof, int len)
{
    // SOF payload: precision(1) + height(2) + width(2) + ncomp(1) = 6 bytes
    // then: id(1) + hv(1) + qt(1) per component
    if (len < 6)
        return MPP_FMT_YUV420P;
    int ncomp = sof[5];
    if (ncomp > 3 || len < 6 + ncomp * 3)
        return MPP_FMT_YUV420P;

    uint8_t h_cnt[3] = {0}, v_cnt[3] = {0};
    for (int i = 0; i < ncomp && i < 3; i++) {
        h_cnt[i] = sof[6 + i * 3 + 1] >> 4;
        v_cnt[i] = sof[6 + i * 3 + 1] & 0xf;
    }

    uint32_t hf = h_cnt[2] | (h_cnt[1] << 4) | (h_cnt[0] << 8);
    uint32_t vf = v_cnt[2] | (v_cnt[1] << 4) | (v_cnt[0] << 8);

    aicimage_debug("AicImage: JPEG SOF ncomp=%d h=[%d,%d,%d] v=[%d,%d,%d] hf=0x%03x vf=0x%03x",
             ncomp, h_cnt[0], h_cnt[1], h_cnt[2], v_cnt[0], v_cnt[1], v_cnt[2], hf, vf);

    if (hf == 0x211 && vf == 0x211) return MPP_FMT_YUV420P;
    if (hf == 0x211 && vf == 0x111) return MPP_FMT_YUV422P;
    if (hf == 0x111 && vf == 0x111) return MPP_FMT_YUV444P;
    if (hf == 0x111 && vf == 0x222) return MPP_FMT_YUV444P;
    if (h_cnt[1] == 0 && v_cnt[1] == 0 && h_cnt[2] == 0 && v_cnt[2] == 0)
        return MPP_FMT_YUV400;
    return MPP_FMT_YUV420P;
}

static bool parseJpegHeader(const QByteArray &data, int *w, int *h,
                            enum mpp_pixel_format *fmt)
{
    if (data.size() < 4)
        return false;
    int pos = 2;
    while (pos + 4 <= data.size()) {
        if ((quint8)data[pos] != 0xFF)
            return false;
        quint8 marker = (quint8)data[pos + 1];
        if (marker == 0x00) {
            pos++;
            continue;
        }
        if (marker == 0xD9 || marker == 0xDA) break;
        if (marker >= JPEG_SOF0 && marker <= JPEG_SOF0 + 3) {
            quint16 len = ((quint8)data[pos+2] << 8) | (quint8)data[pos+3];
            if (pos + len > data.size())
                return false;
            *h = ((quint8)data[pos+5] << 8) | (quint8)data[pos+6];
            *w = ((quint8)data[pos+7] << 8) | (quint8)data[pos+8];
            // len includes 2-byte length field; SOF payload = len - 2
            *fmt = detectJpegYuvFormat(
                (const uchar *)data.constData() + pos + 4, len - 2);
            return true;
        }
        if (pos + 4 > data.size())
            return false;
        quint16 len = ((quint8)data[pos+2] << 8) | (quint8)data[pos+3];
        pos += 2 + len;
    }
    return false;
}

// --- JPEG stream parser for canRead(): read-and-parse as we go ---
// Walks the JPEG marker stream with 2-byte SOI and 4-byte segment
// headers, seeking over segment payloads instead of reading them, so
// the SOF marker is found no matter how large the preceding segments
// are (e.g. big EXIF). The device position is restored on return.
static bool canReadJpeg(QIODevice *device)
{
    if (device->isSequential())
        return false;   // cannot restore position safely; let Qt fall back

    qint64 orig = device->pos();
    bool ok = false;

    QByteArray soi = device->read(2);
    if (soi.size() == 2
        && (((quint8)soi[0] << 8) | (quint8)soi[1]) == JPEG_SOI) {
        while (true) {
            QByteArray hdr = device->read(4);
            if (hdr.size() != 4)
                break;
            if ((quint8)hdr[0] != 0xFF)
                break;
            quint8 marker = (quint8)hdr[1];
            if (marker == 0x00 || marker == 0xFF) {
                // Fill byte: step back and continue byte-wise
                if (!device->seek(device->pos() - 3))
                    break;
                continue;
            }
            if (marker == 0xD9 || marker == 0xDA)
                break;              // EOI/SOS before any SOF
            quint16 len = ((quint8)hdr[2] << 8) | (quint8)hdr[3];
            if (marker >= JPEG_SOF0 && marker <= JPEG_SOF0 + 3) {
                ok = (len >= 8);    // valid SOF segment
                break;
            }
            if (len < 2)
                break;
            if (!device->seek(device->pos() + (len - 2)))
                break;              // skip segment payload
        }
    }

    device->seek(orig);
    return ok;
}

// --- PNG header parser: IHDR chunk ---
// Returns false on error. *alpha is set to true for RGBA, false for RGB.
// PNG IHDR: sig(8) + len(4) + "IHDR"(4) + w(4) + h(4) + bit_depth(1) +
//           color_type(1) + compression(1) + filter(1) + interlace(1)
static bool parsePngHeader(const QByteArray &data, int *w, int *h, bool *alpha)
{
    if (data.size() < 26)
        return false;
    *w = ((quint8)data[16] << 24) | ((quint8)data[17] << 16)
       | ((quint8)data[18] << 8)  | (quint8)data[19];
    *h = ((quint8)data[20] << 24) | ((quint8)data[21] << 16)
       | ((quint8)data[22] << 8)  | (quint8)data[23];
    // bit_depth at offset 24, color_type at offset 25
    int colorType = (quint8)data[25];
    *alpha = (colorType != 2);  // color_type 2 = RGB, others have alpha
    return true;
}

// --- External frame allocator (DMA-BUF owned by us, not by decoder) ---

struct ExtFrameAllocator {
    struct frame_allocator base;
    struct mpp_frame frame;
};

static int extAllocFrame(struct frame_allocator *p, struct mpp_frame *f,
                          int w, int h, enum mpp_pixel_format fmt)
{
    Q_UNUSED(w) Q_UNUSED(h) Q_UNUSED(fmt)
    struct ExtFrameAllocator *impl = (struct ExtFrameAllocator *)p;
    memcpy(f, &impl->frame, sizeof(struct mpp_frame));
    return 0;
}

static int extFreeFrame(struct frame_allocator *, struct mpp_frame *) { return 0; }
static int extCloseAllocator(struct frame_allocator *p)
{
    free(p);
    return 0;
}

static struct alloc_ops extOps = { extAllocFrame, extFreeFrame, extCloseAllocator };

static struct frame_allocator *extAllocatorOpen(struct mpp_frame *f)
{
    struct ExtFrameAllocator *impl =
        (struct ExtFrameAllocator *)calloc(1, sizeof(*impl));
    if (!impl) return nullptr;
    memcpy(&impl->frame, f, sizeof(*f));
    impl->base.ops = &extOps;
    return &impl->base;
}

// Set buf_size[3] from frame's format and dimensions
static void setFrameBufSize(struct mpp_frame *f, int *bufSize)
{
    int w = f->buf.size.width;
    int h = f->buf.size.height;
    int alignH, stride;

    switch (f->buf.format) {
    case MPP_FMT_ARGB_8888:
    case MPP_FMT_XRGB_8888:
        alignH = (h + 15) & ~15;
        stride = ALIGN_8B(w * 4);
        f->buf.stride[0] = stride;
        bufSize[0] = stride * alignH;
        bufSize[1] = bufSize[2] = 0;
        break;
    case MPP_FMT_RGB_888:
    case MPP_FMT_BGR_888:
        alignH = (h + 15) & ~15;
        stride = ALIGN_8B(w * 3);
        f->buf.stride[0] = stride;
        bufSize[0] = stride * alignH;
        bufSize[1] = bufSize[2] = 0;
        break;
    case MPP_FMT_RGB_565:
        alignH = (h + 15) & ~15;
        stride = ALIGN_8B(w * 2);
        f->buf.stride[0] = stride;
        bufSize[0] = stride * alignH;
        bufSize[1] = bufSize[2] = 0;
        break;
    case MPP_FMT_YUV420P:
        f->buf.stride[0] = ALIGN_8B(w);
        f->buf.stride[1] = ALIGN_8B(w / 2);
        f->buf.stride[2] = ALIGN_8B(w / 2);
        bufSize[0] = f->buf.stride[0] * h;
        bufSize[1] = f->buf.stride[1] * (h / 2);
        bufSize[2] = f->buf.stride[2] * (h / 2);
        break;
    case MPP_FMT_YUV422P:
        f->buf.stride[0] = ALIGN_8B(w);
        f->buf.stride[1] = ALIGN_8B(w / 2);
        f->buf.stride[2] = f->buf.stride[1];
        bufSize[0] = f->buf.stride[0] * h;
        bufSize[1] = f->buf.stride[1] * h;
        bufSize[2] = f->buf.stride[2] * h;
        break;
    case MPP_FMT_YUV444P:
        f->buf.stride[0] = ALIGN_8B(w);
        f->buf.stride[1] = ALIGN_8B(w);
        f->buf.stride[2] = ALIGN_8B(w);
        bufSize[0] = f->buf.stride[0] * h;
        bufSize[1] = f->buf.stride[1] * h;
        bufSize[2] = f->buf.stride[2] * h;
        break;
    case MPP_FMT_YUV400:
        f->buf.stride[0] = ALIGN_8B(w);
        bufSize[0] = f->buf.stride[0] * h;
        bufSize[1] = bufSize[2] = 0;
        break;
    default:
        f->buf.stride[0] = ALIGN_8B(w);
        bufSize[0] = f->buf.stride[0] * h;
        bufSize[1] = bufSize[2] = 0;
        break;
    }
}

// --- DMA-BUF fd stored in QImage metadata, no cross-module dependency ---

static void tagImageFd(QImage &img, int fd)
{
    img.setText(QStringLiteral("AicDmaBuf"), QString::number(fd));
    img.setText(QStringLiteral("AicDmaBufAddr"),
                QString::number(reinterpret_cast<quintptr>(img.constBits())));
}

// --- Decode entry point ---

struct DmaBufCleanupInfo {
    uchar *map;
    int size;
    int fd;
};

static void dmaBufCleanup(void *info)
{
    DmaBufCleanupInfo *ctx = static_cast<DmaBufCleanupInfo *>(info);
    if (ctx->map)
        dmabuf_munmap(ctx->map, ctx->size);
    if (ctx->fd >= 0)
        close(ctx->fd);
    delete ctx;
}

// --- Decode context: holds decoder output and DMA-BUF state ---

struct DecCtx {
    int w, h;
    int bufSize[3];
    int planeFd[3];
    uchar *planeMap[3];
    struct mpp_frame decFrame;
    int dmaHeapFd;
    int planeCount;
    bool isYuv;
    enum mpp_pixel_format pixFmt;  // decoder output format (YUV)
    enum mpp_pixel_format outFmt;   // desired RGB format

    DecCtx() : dmaHeapFd(-1), planeCount(0), isYuv(false) {
        bufSize[0] = bufSize[1] = bufSize[2] = 0;
        planeFd[0] = planeFd[1] = planeFd[2] = -1;
        planeMap[0] = planeMap[1] = planeMap[2] = nullptr;
    }
    void freeBuffers() {
        for (int i = 0; i < 3; i++) {
            if (bufSize[i] > 0 && planeMap[i])
                dmabuf_munmap(planeMap[i], bufSize[i]);
            if (planeFd[i] >= 0)
                close(planeFd[i]);
        }
    }
    ~DecCtx()
    {
        freeBuffers();
        if (dmaHeapFd >= 0)
            dmabuf_device_close(dmaHeapFd);
    }
};

// Run MPP decoder: allocate DMA-BUFs, decode, return frame in |ctx|.
// Returns false on error (ctx buffers are cleaned up).
static bool runDecoder(QIODevice *device, ImageType imgType, DecCtx *ctx)
{
    QByteArray data;
    bool alpha, ok;
    int i;
    struct mpp_decoder *dec;
    struct frame_allocator *allocator;
    struct decode_config config;
    struct mpp_packet packet;
    struct mpp_frame outFrame;

    data = device->readAll();
    if (data.isEmpty()) {
        aicimage_debug("AicImage: readAll empty");
        return false;
    }

    if (imgType == TypeJpeg) {
        if (!parseJpegHeader(data, &ctx->w, &ctx->h, &ctx->pixFmt)) {
            aicimage_debug("AicImage: parseJpegHeader failed");
            return false;
        }
        if (kernelMajorVersion() >= 6) {
            // Linux 6.x MJPEG decoder outputs RGB888 directly: skip the
            // YUV->RGB conversion and take the zero-copy RGB path
            // (same as PNG below). BGR_888 is the DRM variant that
            // stores R,G,B bytes, matching QImage::Format_RGB888.
            ctx->pixFmt = MPP_FMT_BGR_888;
            aicimage_debug("AicImage: kernel %d -> JPEG RGB888 direct output",
                     kernelMajorVersion());
        }
        ctx->outFmt = MPP_FMT_BGR_888;
    } else {
        if (!parsePngHeader(data, &ctx->w, &ctx->h, &alpha)) {
            aicimage_debug("AicImage: parsePngHeader failed");
            return false;
        }
        ctx->pixFmt = alpha ? MPP_FMT_ARGB_8888 : MPP_FMT_BGR_888;
        ctx->outFmt = ctx->pixFmt;
    }
    if (ctx->w <= 0 || ctx->h <= 0) {
        aicimage_debug("AicImage: bad size %dx%d", ctx->w, ctx->h);
        return false;
    }
    aicimage_debug("AicImage: decode %dx%d fmt=%d", ctx->w, ctx->h, ctx->pixFmt);

    dec = mpp_decoder_create(codecForType(imgType));
    if (!dec) {
        aicimage_debug("AicImage: mpp_decoder_create failed");
        return false;
    }

    ctx->dmaHeapFd = dmabuf_device_open();
    if (ctx->dmaHeapFd < 0) {
        aicimage_debug("AicImage: dmabuf_device_open failed");
        mpp_decoder_destory(dec);
        return false;
    }

    memset(&ctx->decFrame, 0, sizeof(ctx->decFrame));
    ctx->decFrame.buf.size.width  = ctx->w;
    ctx->decFrame.buf.size.height = ctx->h;
    ctx->decFrame.buf.format = ctx->pixFmt;
    ctx->decFrame.buf.buf_type = MPP_DMA_BUF_FD;

    setFrameBufSize(&ctx->decFrame, ctx->bufSize);
    ctx->isYuv = (ctx->bufSize[1] > 0 || ctx->pixFmt == MPP_FMT_YUV400);
    ctx->planeCount = ctx->isYuv ? (ctx->bufSize[1] > 0 ? 3 : 1) : 1;

    ok = true;
    for (i = 0; i < 3 && ok; i++) {
        if (ctx->bufSize[i] <= 0) continue;
        ctx->planeFd[i] = dmabuf_alloc(ctx->dmaHeapFd, ctx->bufSize[i]);
        if (ctx->planeFd[i] < 0) {
            ok = false;
            break;
        }
        // The heap may reuse pages whose cpu cache lines are still
        // dirty or valid from a previous owner; write them back and
        // invalidate now, so no stale line can survive past the
        // decoder writes and be read back by the cpu later.
        dmabuf_sync(ctx->planeFd[i], CACHE_FLUSH);
        ctx->planeMap[i] = dmabuf_mmap(ctx->planeFd[i], ctx->bufSize[i]);
        if (!ctx->planeMap[i]) {
            ok = false;
            break;
        }
        ctx->decFrame.buf.fd[i] = ctx->planeFd[i];
    }
    if (!ok) {
        aicimage_debug("AicImage: dmabuf_alloc/mmap failed");
        mpp_decoder_destory(dec);
        return false;
    }

    allocator = extAllocatorOpen(&ctx->decFrame);
    if (!allocator) {
        aicimage_debug("AicImage: extAllocatorOpen failed");
        mpp_decoder_destory(dec);
        return false;
    }
    if (mpp_decoder_control(dec, MPP_DEC_INIT_CMD_SET_EXT_FRAME_ALLOCATOR,
                            (void *)allocator) != 0) {
        aicimage_debug("AicImage: SET_EXT_FRAME_ALLOCATOR failed");
        extCloseAllocator(allocator);
        mpp_decoder_destory(dec);
        return false;
    }

    memset(&config, 0, sizeof(config));
    config.pix_fmt = ctx->pixFmt;
    config.bitstream_buffer_size = (data.size() + 1023) & ~1023;
    config.packet_count = 1;
    config.extra_frame_num = 0;
    if (mpp_decoder_init(dec, &config) != 0) {
        aicimage_debug("AicImage: mpp_decoder_init failed (fmt=%d)", ctx->pixFmt);
        mpp_decoder_destory(dec);
        return false;
    }

    memset(&packet, 0, sizeof(packet));
    if (mpp_decoder_get_packet(dec, &packet, data.size()) != DEC_OK) {
        aicimage_debug("AicImage: mpp_decoder_get_packet failed");
        mpp_decoder_destory(dec);
        return false;
    }
    memcpy(packet.data, data.constData(), data.size());
    packet.size = data.size();
    packet.flag = PACKET_FLAG_EOS;
    mpp_decoder_put_packet(dec, &packet);

    int decRet = mpp_decoder_decode(dec);
    if (decRet != DEC_OK) {
        aicimage_debug("AicImage: mpp_decoder_decode failed ret=%d", decRet);
        mpp_decoder_destory(dec);
        return false;
    }

    memset(&outFrame, 0, sizeof(outFrame));
    int frameRet = mpp_decoder_get_frame(dec, &outFrame);
    if (frameRet != DEC_OK) {
        aicimage_debug("AicImage: mpp_decoder_get_frame failed ret=%d", frameRet);
        mpp_decoder_destory(dec);
        return false;
    }
    mpp_decoder_put_frame(dec, &outFrame);
    mpp_decoder_destory(dec);

    ctx->w = outFrame.buf.size.width;
    ctx->h = outFrame.buf.size.height;
    return true;
}

// Write one YUV pixel to RGB output. |dst| points to the current pixel.
static inline void yuvPixelToRgb(const uchar *yPlane, const uchar *uPlane,
                                  const uchar *vPlane, int row, int col,
                                  int yStride, int uvStride,
                                  enum mpp_pixel_format pixFmt,
                                  uchar *dst, bool isRgb888)
{
    int y, u, v, r, g, b;
    QRgb *rgba;

    y = yPlane[row * yStride + col];
    u = 0; v = 0;
    if (pixFmt == MPP_FMT_YUV420P) {
        u = uPlane[(row/2) * uvStride + (col/2)] - 128;
        v = vPlane[(row/2) * uvStride + (col/2)] - 128;
    } else if (pixFmt == MPP_FMT_YUV422P) {
        u = uPlane[row * uvStride + (col/2)] - 128;
        v = vPlane[row * uvStride + (col/2)] - 128;
    } else if (pixFmt == MPP_FMT_YUV444P) {
        u = uPlane[row * uvStride + col] - 128;
        v = vPlane[row * uvStride + col] - 128;
    }
    r = y + ((359 * v) >> 8); if (r < 0) r = 0; if (r > 255) r = 255;
    g = y - ((88 * u + 183 * v) >> 8); if (g < 0) g = 0; if (g > 255) g = 255;
    b = y + ((454 * u) >> 8); if (b < 0) b = 0; if (b > 255) b = 255;
    if (isRgb888) {
        // MPP_FMT_BGR_888 is 24 bpp [23:0] B:G:R little-endian, so the
        // bytes in memory are R,G,B -- QImage::Format_RGB888's layout.
        dst[0] = r; dst[1] = g; dst[2] = b;
    } else {
        rgba = (QRgb *)dst;
        *rgba = qRgba(r, g, b, 255);
    }
}

// Map MPP decoder output format to the matching QImage format (and bytes
// per pixel). MPP_FMT_ARGB_8888 is 0xAARRGGBB, i.e. B,G,R,A in
// little-endian memory, which is QImage::Format_ARGB32. MPP_FMT_BGR_888
// is DRM_FORMAT_BGR888: packed 24 bpp, [23:0] B:G:R little-endian, so the
// bytes in memory are R,G,B, which is QImage::Format_RGB888. (The
// similarly named MPP_FMT_RGB_888 stores B,G,R and must not be used with
// a Format_RGB888 QImage on a Qt that has no Format_BGR888.)
// Reject anything else instead of silently treating it as a 3-byte
// format: a 32-bit format falling into the 3-byte path would corrupt
// every row.
static QImage::Format qimageFormatFor(enum mpp_pixel_format fmt, int *bpp)
{
    switch (fmt) {
    case MPP_FMT_ARGB_8888:
        if (bpp)
            *bpp = 4;
        return QImage::Format_ARGB32;
    case MPP_FMT_BGR_888:
        if (bpp)
            *bpp = 3;
        return QImage::Format_RGB888;
    default:
        if (bpp)
            *bpp = 0;
        return QImage::Format_Invalid;
    }
}

// Convert decoded YUV planes to RGB DMA-BUF QImage.
// Tries GE2D CSC first, then CPU DMA-BUF, then heap QImage.
static QImage yuvToRgb(const DecCtx &ctx)
{
    int bpp, cpuStride, cpuSize, cpuFd, yStride, uvStride;
    int row, col, step;
    bool isRgb888;
    uchar *cpuMap, *dst;
    const uchar *yPlane, *uPlane, *vPlane;
    DmaBufCleanupInfo *cl;
#ifdef AIC_MPP_GE
    int rgbStride, rgbSize, rgbFd;
    uchar *rgbMap;
    struct mpp_ge *ge;
    struct ge_bitblt blt;
#endif
    QImage::Format qFmt;
    QImage img, out;

    qFmt = qimageFormatFor(ctx.outFmt, &bpp);
    if (qFmt == QImage::Format_Invalid) {
        qWarning("AicImage: unsupported RGB output format %d", ctx.outFmt);
        return QImage();
    }

#ifdef AIC_MPP_GE
    // Try GE2D CSC first
    rgbStride = ALIGN_8B(ctx.w * bpp);
    rgbSize = rgbStride * ctx.h;
    rgbFd = dmabuf_alloc(ctx.dmaHeapFd, rgbSize);
    if (rgbFd >= 0) {
        // Same as the decoder buffers above: the heap reuses pages,
        // clear their stale lines before the CSC writes them.
        dmabuf_sync(rgbFd, CACHE_FLUSH);
        rgbMap = dmabuf_mmap(rgbFd, rgbSize);
        if (rgbMap) {
            ge = mpp_ge_open();
            if (ge) {
                memset(&blt, 0, sizeof(blt));
                blt.src_buf.buf_type = MPP_DMA_BUF_FD;
                blt.src_buf.fd[0] = ctx.planeFd[0];
                blt.src_buf.fd[1] = ctx.planeFd[1];
                blt.src_buf.fd[2] = ctx.planeFd[2];
                blt.src_buf.stride[0] = ctx.decFrame.buf.stride[0];
                blt.src_buf.stride[1] = ctx.decFrame.buf.stride[1];
                blt.src_buf.stride[2] = ctx.decFrame.buf.stride[2];
                blt.src_buf.size = {ctx.w, ctx.h};
                blt.src_buf.format = ctx.pixFmt;
                blt.src_buf.crop_en = 1;
                blt.src_buf.crop = {0, 0, ctx.w, ctx.h};

                blt.dst_buf.buf_type = MPP_DMA_BUF_FD;
                blt.dst_buf.fd[0] = rgbFd;
                blt.dst_buf.stride[0] = rgbStride;
                blt.dst_buf.size = {ctx.w, ctx.h};
                blt.dst_buf.format = ctx.outFmt;
                blt.dst_buf.crop_en = 1;
                blt.dst_buf.crop = {0, 0, ctx.w, ctx.h};

                if (mpp_ge_bitblt(ge, &blt) == 0) {
                    mpp_ge_emit(ge);
                    mpp_ge_sync(ge);
                    mpp_ge_close(ge);

                    cl = new DmaBufCleanupInfo;
                    cl->map = rgbMap; cl->size = rgbSize;
                    cl->fd = rgbFd;
                    img = QImage(rgbMap, ctx.w, ctx.h, rgbStride, qFmt,
                                 dmaBufCleanup, cl);
                    tagImageFd(img, rgbFd);
                    return img;
                }
                aicimage_debug("AicImage: GE2D CSC failed, using CPU");
                mpp_ge_close(ge);
            }
            dmabuf_munmap(rgbMap, rgbSize);
        }
        close(rgbFd);
    }
#endif  // AIC_MPP_GE

    // CPU fallback
    cpuStride = ALIGN_8B(ctx.w * bpp);
    cpuSize = cpuStride * ctx.h;
    cpuFd = dmabuf_alloc(ctx.dmaHeapFd, cpuSize);
    if (cpuFd >= 0) {
        cpuMap = dmabuf_mmap(cpuFd, cpuSize);
        if (cpuMap) {
            isRgb888 = (qFmt == QImage::Format_RGB888);
            yPlane = ctx.planeMap[0];
            uPlane = ctx.planeMap[1];
            vPlane = ctx.planeMap[2];
            yStride  = ctx.decFrame.buf.stride[0];
            uvStride = ctx.decFrame.buf.stride[1];
            step = isRgb888 ? 3 : 4;
            out = QImage(cpuMap, ctx.w, ctx.h, cpuStride, qFmt);
            for (row = 0; row < ctx.h; row++) {
                dst = out.scanLine(row);
                for (col = 0; col < ctx.w; col++)
                    yuvPixelToRgb(yPlane, uPlane, vPlane, row, col,
                                  yStride, uvStride, ctx.pixFmt,
                                  dst + col * step, isRgb888);
            }
            // The pixels were written from the cpu: clean the cache
            // lines, or a dma master reading this buffer would see
            // the stale memory contents.
            dmabuf_sync(cpuFd, CACHE_CLEAN);
            cl = new DmaBufCleanupInfo;
            cl->map = cpuMap; cl->size = cpuSize;
            cl->fd = cpuFd;
            out = QImage(cpuMap, ctx.w, ctx.h, cpuStride, qFmt,
                         dmaBufCleanup, cl);
            tagImageFd(out, cpuFd);
            return out;
        }
        close(cpuFd);
    }

    // Total fallback: heap QImage
    img = QImage(ctx.w, ctx.h, qFmt);
    if (img.isNull()) return img;
    isRgb888 = (qFmt == QImage::Format_RGB888);
    yPlane = ctx.planeMap[0];
    uPlane = ctx.planeMap[1];
    vPlane = ctx.planeMap[2];
    yStride  = ctx.decFrame.buf.stride[0];
    uvStride = ctx.decFrame.buf.stride[1];
    step = isRgb888 ? 3 : 4;
    for (row = 0; row < ctx.h; row++) {
        dst = img.scanLine(row);
        for (col = 0; col < ctx.w; col++)
            yuvPixelToRgb(yPlane, uPlane, vPlane, row, col,
                          yStride, uvStride, ctx.pixFmt,
                          dst + col * step, isRgb888);
    }
    return img;
}

static QImage decodeImage(QIODevice *device, ImageType imgType)
{
    DecCtx ctx;
    QImage::Format qFmt;
    DmaBufCleanupInfo *cl;
    QImage out;

    if (!runDecoder(device, imgType, &ctx)) {
        qWarning("AicImage: decode FAILED");
        return QImage();
    }
    aicimage_debug("AicImage: HW decode SUCCESS %dx%d", ctx.w, ctx.h);

    if (ctx.isYuv)
        return yuvToRgb(ctx);

    // RGB path (PNG) — zero-copy DMA-BUF
    qFmt = qimageFormatFor(ctx.outFmt, nullptr);
    if (qFmt == QImage::Format_Invalid) {
        qWarning("AicImage: unsupported RGB output format %d", ctx.outFmt);
        return QImage();
    }
    cl = new DmaBufCleanupInfo;
    cl->map = ctx.planeMap[0];
    cl->size = ctx.bufSize[0];
    cl->fd = ctx.planeFd[0];

    // Transfer ownership to QImage cleanup; prevent DecCtx double-free
    ctx.planeMap[0] = nullptr;
    ctx.planeFd[0] = -1;

    out = QImage(cl->map, ctx.w, ctx.h, ctx.decFrame.buf.stride[0],
                 qFmt, dmaBufCleanup, cl);
    tagImageFd(out, cl->fd);
    return out;
}

// --- Public API ---

AicImageHandler::AicImageHandler() {}
AicImageHandler::~AicImageHandler() {}

bool AicImageHandler::canRead() const
{
    aicimage_debug("AicImage: canRead() const called");
    if (!checkHardware()) {
        aicimage_debug("AicImage: canRead() -> false (no hardware)");
        return false;
    }
    bool ok = canRead(device());
    aicimage_debug("AicImage: canRead() -> %d", ok);
    return ok;
}

bool AicImageHandler::read(QImage *image)
{
    aicimage_debug("AicImage: read() called");
    if (!image || !device()) {
        aicimage_debug("AicImage: read() -> false (null image or device)");
        return false;
    }

    ImageType t = detectType(device());
    aicimage_debug("AicImage: read() detectType=%d", (int)t);
    if (t == TypeNone) {
        aicimage_debug("AicImage: read() -> false (TypeNone)");
        return false;
    }

    QImage decoded = decodeImage(device(), t);
    aicimage_debug("AicImage: read() decoded.isNull=%d size=%dx%d",
             decoded.isNull(), decoded.width(), decoded.height());
    if (decoded.isNull())
        return false;

    *image = decoded;
    aicimage_debug("AicImage: read() after assign: isNull=%d %dx%d fmt=%d bits=%p",
             image->isNull(), image->width(), image->height(),
             (int)image->format(), image->constBits());
    return true;
}

bool AicImageHandler::canRead(QIODevice *device)
{
    ImageType t = detectType(device);
    aicimage_debug("AicImage: canRead type=%d jpeg=%d", (int)t, t == TypeJpeg);
    if (t == TypeNone)
        return false;
    // For JPEG, verify the header is parseable; otherwise Qt won't
    // fall back to the built-in decoder if our read() later fails.
    // Walk the marker stream instead of peeking a fixed window: the
    // SOF may sit beyond 4KB when large EXIF segments precede it.
    if (t == TypeJpeg)
        return canReadJpeg(device);
    return true;
}
