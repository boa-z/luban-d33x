/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#include "lvgl.h"
#if LV_USE_MPP_DEC
#include <unistd.h>
#include <stdlib.h>
#include <time.h>
#include <sys/time.h>
#include <stdio.h>
#include <sys/mman.h>
#include <signal.h>
#include <string.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <linux/dma-buf.h>
#include "mpp_decoder.h"
#include "frame_allocator.h"
#include "lv_mpp_dec.h"
#include "aic_ui.h"
#include "dma_allocator.h"
#include "lvgl_compat.h"

static lv_image_decoder_t *mpp_dec = NULL;

static inline bool lv_fmt_is_yuv(lv_color_format_t fmt)
{
    if (fmt >= LV_COLOR_FORMAT_YUV_START)
        return true;
    else
        return false;
}

static inline enum mpp_pixel_format lv_fmt_to_mpp_fmt(lv_color_format_t cf)
{
    switch(cf) {
        case LV_COLOR_FORMAT_RGB565:
            return MPP_FMT_RGB_565;
        case LV_COLOR_FORMAT_RGB888:
            return MPP_FMT_RGB_888;
        case LV_COLOR_FORMAT_ARGB8888:
            return MPP_FMT_ARGB_8888;
        case LV_COLOR_FORMAT_XRGB8888:
            return MPP_FMT_XRGB_8888;
#if LVGL_VERSION_MINOR >= 5
        case LV_COLOR_FORMAT_I420:
            return MPP_FMT_YUV420P;
        case LV_COLOR_FORMAT_I422:
            return MPP_FMT_YUV422P;
        case LV_COLOR_FORMAT_I444:
            return MPP_FMT_YUV444P;
        case LV_COLOR_FORMAT_I400:
            return MPP_FMT_YUV400;
        case LV_COLOR_FORMAT_A8:
            return MPP_FMT_A8;
        default:
            LV_LOG_ERROR("unsupported format:%d", cf);
            return MPP_FMT_ARGB_8888;
#else
        /* 9.1 mapped these through lv_ge2d, whose table differs per backend: drm
         * to RGB888, fbdev to the matching YUV format; the values must match */
#if USE_DRM
        case LV_COLOR_FORMAT_I420:
        case LV_COLOR_FORMAT_I422:
        case LV_COLOR_FORMAT_I444:
        case LV_COLOR_FORMAT_I400:
            return MPP_FMT_RGB_888;
#else
        case LV_COLOR_FORMAT_I420:
            return MPP_FMT_YUV420P;
        case LV_COLOR_FORMAT_I422:
            return MPP_FMT_YUV422P;
        case LV_COLOR_FORMAT_I444:
            return MPP_FMT_YUV444P;
        case LV_COLOR_FORMAT_I400:
            return MPP_FMT_YUV400;
#endif
        default:
            LV_LOG_ERROR("unsupported format:%d", cf);
            return (enum mpp_pixel_format)LV_COLOR_FORMAT_RGB565;
#endif
    }
}

#define PNG_HEADER_SIZE (8 + 12 + 13) //png signature + IHDR chunk
#define PNGSIG 0x89504e470d0a1a0aull
#define MNGSIG 0x8a4d4e470d0a1a0aull
#define JPEG_SOI 0xFFD8
#define JPEG_SOF 0xFFC0
#define ALIGN_16B(x) (((x) + (15)) & ~(15))
#define ALIGN_8B(x)  (((x) + (7)) & ~(7))

#define CHECK_RET(func, ret)  do {\
                            if (func != ret) {\
                                LV_LOG_ERROR("Invalid status");\
                                res = LV_RESULT_INVALID;\
                                goto out;\
                            }\
                         } while (0)

#define CHECK_PTR(ptr)  do {\
                            if (ptr == NULL) {\
                                LV_LOG_ERROR("ptr == NULL");\
                                res = LV_RESULT_INVALID;\
                                goto out;\
                            }\
                        } while (0)

typedef struct {
    lv_mutex_t lock;
    int32_t cache_num;
    int32_t max_num;
} mpp_cache_t;

static inline bool image_cache_check(mpp_cache_t *mpp_cache);

static lv_color_format_t mpp_fmt_to_lv_fmt(enum mpp_pixel_format cf)
{
    lv_color_format_t fmt = LV_COLOR_FORMAT_ARGB8888;

    switch(cf) {
        case MPP_FMT_RGB_565:
            fmt = LV_COLOR_FORMAT_RGB565;
            break;
        case MPP_FMT_RGB_888:
            fmt = LV_COLOR_FORMAT_RGB888;
            break;
        case MPP_FMT_ARGB_8888:
            fmt = LV_COLOR_FORMAT_ARGB8888;
            break;
        case MPP_FMT_XRGB_8888:
            fmt = LV_COLOR_FORMAT_XRGB8888;
            break;
        case MPP_FMT_YUV420P:
            fmt = LV_COLOR_FORMAT_I420;
            break;
        case MPP_FMT_YUV422P:
            fmt = LV_COLOR_FORMAT_I422;
            break;
        case MPP_FMT_YUV444P:
            fmt = LV_COLOR_FORMAT_I444;
            break;
        case MPP_FMT_YUV400:
            fmt = LV_COLOR_FORMAT_I400;
            break;
#if LVGL_VERSION_MINOR >= 5
        case MPP_FMT_A8:
            fmt = LV_COLOR_FORMAT_A8;
            break;
#endif
        default:
            LV_LOG_ERROR("unsupported format:%d", cf);
            break;
    }

    return fmt;
}

static int mpp_get_rgb_stride(int width, enum mpp_pixel_format fmt)
{
    int stride;

    switch(fmt) {
        case MPP_FMT_RGB_565:
            stride = ALIGN_16B(width) * 2;
            break;
        case MPP_FMT_RGB_888:
            stride = ALIGN_16B(width) * 3;
            break;
        case MPP_FMT_ARGB_8888:
            stride = ALIGN_16B(width) * 4;
            break;
        case MPP_FMT_XRGB_8888:
            stride = ALIGN_16B(width) * 4;
            break;
        default:
            stride = ALIGN_16B(width) * 4;
            LV_LOG_ERROR("unsupported format:%d", fmt);
            break;
    }
    return stride;
}

static inline bool image_suffix_is_jpg(const char *ptr)
{
    return (lv_mpp_dec_suffix_is(ptr, ".jpg", 4) || lv_mpp_dec_suffix_is(ptr, ".jpeg", 5)
            || lv_mpp_dec_suffix_is(ptr, ".JPG", 4) || lv_mpp_dec_suffix_is(ptr, ".JPEG", 5));
}

struct lv_stream_t
{
    lv_fs_file_t f;
    int cur_index;
    const uint8_t *src;
    int is_file;
    int data_size;
};

static inline uint64_t stream_to_u64(uint8_t *ptr)
{
    return ((uint64_t)ptr[0] << 56) | ((uint64_t)ptr[1] << 48) |
           ((uint64_t)ptr[2] << 40) | ((uint64_t)ptr[3] << 32) |
           ((uint64_t)ptr[4] << 24) | ((uint64_t)ptr[5] << 16) |
           ((uint64_t)ptr[6] << 8) | ((uint64_t)ptr[7]);
}

static inline unsigned int stream_to_u32(uint8_t *ptr)
{
    return ((unsigned int)ptr[0] << 24) |
           ((unsigned int)ptr[1] << 16) |
           ((unsigned int)ptr[2] << 8) |
           (unsigned int)ptr[3];
}

static inline unsigned short stream_to_u16(uint8_t *ptr)
{
    return  ((unsigned int)ptr[0] << 8) | (unsigned int)ptr[1];
}

static lv_fs_res_t lv_aic_stream_open(struct lv_stream_t *stream, const void *src)
{
    lv_fs_res_t res = LV_FS_RES_OK;

    stream->src = ((lv_img_dsc_t *)src)->data;
    stream->cur_index = 0;
    if (lv_image_src_get_type(src) == LV_IMAGE_SRC_FILE) {
        stream->is_file = 1;
        res = lv_fs_open(&stream->f, src, LV_FS_MODE_RD);
    } else {
        stream->is_file = 0;
        stream->data_size = ((lv_img_dsc_t *)src)->data_size;
    }

    return res;
}

static lv_fs_res_t lv_aic_stream_close(struct lv_stream_t *stream)
{
   if (stream->is_file)
        lv_fs_close(&stream->f);

    return LV_FS_RES_OK;
}

static lv_fs_res_t lv_aic_stream_seek(struct lv_stream_t *stream, uint32_t pos, lv_fs_whence_t whence)
{
    lv_fs_res_t res = LV_FS_RES_OK;

    if (stream->is_file) {
        res = lv_fs_seek(&stream->f, pos, whence);
    } else {
        // only support SEEK_CUR
        stream->cur_index += pos;
    }

    return res;
}

static lv_fs_res_t lv_aic_stream_read(struct lv_stream_t *stream, void *buf, uint32_t btr, uint32_t *br)
{
    lv_fs_res_t res = LV_FS_RES_OK;

    if (stream->is_file) {
        res = lv_fs_read(&stream->f, buf, btr, br);
    } else {
        *br = 0;
        if (stream->cur_index + btr <= stream->data_size) {
            memcpy(buf, &stream->src[stream->cur_index], btr);
            stream->cur_index += btr;
            *br = btr;
        } else {
            LV_LOG_WARN("data_size:%d, cur_index:%d", stream->data_size, stream->cur_index);
        }
    }

    return res;
}

static void lv_aic_stream_reset(struct lv_stream_t *stream)
{
    stream->cur_index = 0;
    return;
}

static lv_result_t lv_aic_stream_get_size(struct lv_stream_t *stream, uint32_t *file_size)
{
    lv_result_t res = LV_RESULT_OK;

    if (stream->is_file) {
        lv_fs_seek(&stream->f, 0, SEEK_END);
        lv_fs_tell(&stream->f, file_size);
        lv_fs_seek(&stream->f, 0, SEEK_SET);
    } else {
        *file_size = stream->data_size;
    }

    return res;
}

static int get_jpeg_format(uint8_t *buf, enum mpp_pixel_format *pix_fmt)
{
    int i;
    uint32_t h_count_flag;
    uint32_t v_count_flag;
    uint8_t h_count[3] = { 0 };
    uint8_t v_count[3] = { 0 };
    uint8_t nb_components = *buf++;

    /* h_count/v_count hold 3 components; YCCK/CMYK is decoded by VE to ABGR_8888,
       which LVGL has no format for (B/R swapped) */
    if (nb_components < 1 || nb_components > 3) {
        LV_LOG_ERROR("Not support %d-component JPEG", nb_components);
        return -1;
    }

    for (i = 0; i < nb_components; i++) {
        uint8_t h_v_cnt;

        // skip component id
        buf++;
        h_v_cnt = *buf++;
        h_count[i] = h_v_cnt >> 4;
        v_count[i] = h_v_cnt & 0xf;

        // skip quant_index
        buf++;
    }

    h_count_flag =  h_count[2] | (h_count[1] << 4) | (h_count[0] << 8);
    v_count_flag =  v_count[2] | (v_count[1] << 4) | (v_count[0] << 8);

    if (h_count_flag == 0x211 && v_count_flag == 0x211) {
        *pix_fmt = MPP_FMT_YUV420P;
    } else if (h_count_flag == 0x211 && v_count_flag == 0x111) {
        *pix_fmt = MPP_FMT_YUV422P;
    } else if (h_count_flag == 0x111 && v_count_flag == 0x111) {
        *pix_fmt = MPP_FMT_YUV444P;
    } else if (h_count_flag == 0x111 && v_count_flag == 0x222) {
        *pix_fmt = MPP_FMT_YUV444P;
    } else if (h_count[1] == 0 && v_count[1] == 0 && h_count[2] == 0 &&
               v_count[2] == 0) {
        *pix_fmt = MPP_FMT_YUV400;
    } else {
        LV_LOG_ERROR("Not support format! h_count: %d %d %d, v_count: %d %d %d",
            h_count[0], h_count[1], h_count[2],
            v_count[0], v_count[1], v_count[2]);
        return -1;
    }

#if LVGL_VERSION_MINOR >= 5
    /* JPEG is decoded to RGB by VE (yuv2rgb); sampling above only validates */
#if LV_COLOR_DEPTH == 16
    *pix_fmt = MPP_FMT_RGB_565;
#else
    *pix_fmt = MPP_FMT_RGB_888;
#endif
#endif
    return 0;
}

static inline lv_result_t check_jpeg_soi(struct lv_stream_t *stream)
{
    uint32_t read_num;
    uint8_t buf[128];
    lv_fs_res_t fs_res;
    lv_result_t res = LV_RESULT_OK;

    fs_res = lv_aic_stream_read(stream, buf, 2, &read_num);
    if (fs_res != LV_FS_RES_OK || read_num != 2) {
        res = LV_RESULT_INVALID;
        goto read_err;
    }

    if (buf[0] != 0xff || buf[1] != 0xd8) {
        res = LV_RESULT_INVALID;
        goto read_err;
    }

    if (stream_to_u16(buf) != JPEG_SOI) {
        res = LV_RESULT_INVALID;
        goto read_err;
    }

read_err:
    return res;
}

static lv_result_t jpeg_get_img_size(struct lv_stream_t *stream, int *w, int *h, enum mpp_pixel_format *pix_fmt)
{
    uint32_t read_num;
    uint8_t buf[128];
    lv_fs_res_t fs_res;
    lv_result_t res = LV_RESULT_OK;

    if (check_jpeg_soi(stream) != LV_RESULT_OK) {
        res = LV_RESULT_INVALID;
        goto read_err;
    }

    while (1) {
        int size;
        fs_res = lv_aic_stream_read(stream, buf, 4, &read_num);
        if (fs_res != LV_FS_RES_OK || read_num != 4) {
            res = LV_RESULT_INVALID;
            goto read_err;
        }

        if (stream_to_u16(buf) == JPEG_SOF) {
            fs_res = lv_aic_stream_read(stream, buf, 15, &read_num);
            if (fs_res != LV_FS_RES_OK || read_num != 15) {
                res = LV_RESULT_INVALID;
                goto read_err;
            }

            *h = stream_to_u16(buf + 1);
            *w = stream_to_u16(buf + 3);

#if LVGL_VERSION_MINOR >= 5
            if (get_jpeg_format(buf + 5, pix_fmt) < 0) {
                res = LV_RESULT_INVALID;
                LV_LOG_ERROR("get jpeg format failed");
                goto read_err;
            }
#else
            get_jpeg_format(buf + 5, pix_fmt);
#endif
            break;
        } else {
            size = stream_to_u16(buf + 2);
             fs_res = lv_aic_stream_seek(stream, size - 2, SEEK_CUR);
            if (fs_res != LV_FS_RES_OK) {
                res = LV_RESULT_INVALID;
                goto read_err;
            }
        }
    }
read_err:
    return res;
}

static lv_result_t jpeg_decoder_info(lv_image_decoder_t *decoder, const void *src, lv_image_header_t *header)
{
    lv_fs_res_t fs_res;
    lv_result_t res;
    int width;
    int height;
    enum mpp_pixel_format format = MPP_FMT_ARGB_8888;
    struct lv_stream_t stream;

    fs_res = lv_aic_stream_open(&stream, src);
    if (fs_res != LV_FS_RES_OK)
        return LV_RESULT_INVALID;

    res = jpeg_get_img_size(&stream, &width, &height, &format);
    if (res != LV_RESULT_OK) {
        lv_aic_stream_close(&stream);
        return LV_RESULT_INVALID;
    }

#if defined(MPP_JPEG_DEC_OUT_SIZE_LIMIT_ENABLE)
    int size_shift = jpeg_size_limit(width, height);
    width = width >> size_shift;
    height = height >> size_shift;
    header->reserved_2 = size_shift;
#endif

    header->w = width;
    header->h = height;
    header->cf = mpp_fmt_to_lv_fmt(format);

    // means aic mpp buffer
    header->flags |= LV_IMAGE_FLAGS_USER8;

    if (!lv_fmt_is_yuv(header->cf))
        header->stride = mpp_get_rgb_stride(width, format);

    LV_LOG_INFO("w:%d, h:%d, cf:%d", header->w, header->h, header->cf);
    lv_aic_stream_close(&stream);

    return LV_RESULT_OK;
}

static inline lv_result_t check_png_sig(struct lv_stream_t *stream)
{
    uint32_t read_num;
    unsigned char buf[64];
    uint64_t sig;

    lv_aic_stream_read(stream, buf, 8, &read_num);
    sig = stream_to_u64(buf);
    if (sig != PNGSIG && sig != MNGSIG) {
        return LV_RESULT_INVALID;
    }

    return LV_RESULT_OK;
}

static lv_result_t png_decoder_info(lv_image_decoder_t *decoder, const void *src, lv_image_header_t *header)
{
    lv_fs_res_t res;
    uint32_t read_num;
    uint8_t buf[64];
    struct lv_stream_t stream;
    int color_type;

    res = lv_aic_stream_open(&stream, src);
    if (res != LV_FS_RES_OK) {
        return LV_RESULT_INVALID;
    }

    // read png sig + IHDR chunk
    res = lv_aic_stream_read(&stream, buf, PNG_HEADER_SIZE, &read_num);
    if (res != LV_FS_RES_OK || read_num != PNG_HEADER_SIZE) {
        LV_LOG_ERROR("lv_aic_stream_read failed");
        lv_aic_stream_close(&stream);
        return LV_RESULT_INVALID;
    }

    // check signature
    uint64_t sig = stream_to_u64(buf);
    if (sig != PNGSIG && sig != MNGSIG) {
        LV_LOG_WARN("Invalid PNG signature 0x%08llx.", (unsigned long long)sig);
        lv_aic_stream_close(&stream);
        return LV_RESULT_INVALID;
    }

    header->w = stream_to_u32(buf + 8 + 8);
    header->h = stream_to_u32(buf + 8 + 8 + 4);

    // means aic mpp buffer
    header->flags |= LV_IMAGE_FLAGS_USER8;

    color_type = buf[8 + 8 + 8 + 1];
    if (color_type == 2) {
        header->cf = mpp_fmt_to_lv_fmt(MPP_FMT_RGB_888);
        header->stride = mpp_get_rgb_stride(header->w, MPP_FMT_RGB_888);
    } else {
        header->cf = mpp_fmt_to_lv_fmt(MPP_FMT_ARGB_8888);
        header->stride = mpp_get_rgb_stride(header->w, MPP_FMT_ARGB_8888);
    }

    LV_LOG_INFO("header->w:%d, header->h:%d, header->cf:%d", header->w, header->h, header->cf);
    lv_aic_stream_close(&stream);

    return LV_RESULT_OK;
}

static lv_res_t fake_decoder_info(lv_image_decoder_t *decoder, const void *src, lv_image_header_t *header)
{
    int width;
    int height;
    int alpha_en;
    unsigned int color;

    FAKE_IMAGE_PARSE((char *)src, &width, &height, &alpha_en, &color);
    header->w = width;
    header->h = height;
    header->cf = LV_COLOR_FORMAT_RAW;
    header->stride = ALIGN_8B(width * 4);
    header->flags |= LV_IMAGE_FLAGS_USER8;
    header->flags |= LV_IMAGE_FLAGS_USER5;

    return LV_RES_OK;
}

#if LVGL_VERSION_MINOR >= 5
#define FAKE_IMAGE_MAX 4

static struct {
    char name[64];
    uint8_t ref;
} s_fake_images[FAKE_IMAGE_MAX];

static int fake_image_find(const char *name)
{
    int i;

    for (i = 0; i < FAKE_IMAGE_MAX; i++) {
        if (s_fake_images[i].ref && !strcmp(s_fake_images[i].name, name))
            return i;
    }
    return -1;
}

void fake_image_ref(const char *name)
{
    lv_fs_file_t file;
    int i = fake_image_find(name);

    if (i >= 0) {
        if (s_fake_images[i].ref < 0xff)
            s_fake_images[i].ref++;
        return;
    }

    for (i = 0; i < FAKE_IMAGE_MAX && s_fake_images[i].ref; i++);

    if (i == FAKE_IMAGE_MAX) {
        LV_LOG_WARN("fake image table full, no file for %s", name);
        return;
    }

    lv_strncpy(s_fake_images[i].name, name, sizeof(s_fake_images[i].name));
    s_fake_images[i].ref = 1;

    if (lv_fs_open(&file, name, LV_FS_MODE_WR) != LV_FS_RES_OK)
        LV_LOG_WARN("create fake image file failed: %s", name);
    else
        lv_fs_close(&file);
}

void fake_image_unref(const char *name)
{
    int i = fake_image_find(name);

    if (i < 0)
        return;

    if (--s_fake_images[i].ref == 0) {
        remove(name + 3);
        s_fake_images[i].name[0] = '\0';
    }
}
#endif

static lv_result_t lv_mpp_dec_info(LV_MPP_DEC_INFO_ARGS)
{
    const void *image_src = LV_MPP_DEC_INFO_SRC;
    char* ptr = NULL;
    lv_result_t res = LV_RESULT_INVALID;

    if (lv_image_src_get_type(image_src) == LV_IMAGE_SRC_FILE) {
        ptr = strrchr(image_src, '.');
        if (lv_mpp_dec_suffix_is(ptr, ".png", 4)) {
            return png_decoder_info(decoder, image_src, header);
        } else if (image_suffix_is_jpg(ptr)) {
            return jpeg_decoder_info(decoder, image_src, header);
        } else if (lv_mpp_dec_suffix_is(ptr, ".fake", 5)) {
            return fake_decoder_info(decoder, image_src, header);
#if LVGL_VERSION_MINOR >= 5
        } else if (lv_mpp_dec_suffix_is(ptr, ".bin", 4)) {
            struct lv_stream_t stream;
            lv_fs_res_t fs_res;
            uint32_t read_num;

            fs_res = lv_aic_stream_open(&stream, image_src);
            if (fs_res != LV_FS_RES_OK)
                return LV_RESULT_INVALID;

            fs_res = lv_aic_stream_read(&stream, header, sizeof(lv_image_header_t), &read_num);
            lv_aic_stream_close(&stream);

            if (fs_res != LV_FS_RES_OK || read_num != sizeof(lv_image_header_t))
                return LV_RESULT_INVALID;

            if (header->magic != LV_IMAGE_HEADER_MAGIC) {
                header->cf = header->magic;
                header->magic = LV_IMAGE_HEADER_MAGIC;
            }

            if (header->cf != LV_COLOR_FORMAT_A8)
                return LV_RESULT_INVALID;

            header->flags |= LV_IMAGE_FLAGS_USER8;
            header->stride = ALIGN_16B(header->w);
            return LV_RESULT_OK;
#endif
        } else {
            return LV_RESULT_INVALID;
        }
    } else if (lv_image_src_get_type(image_src) == LV_IMAGE_SRC_VARIABLE) {
        lv_color_format_t cf = ((lv_img_dsc_t *)image_src)->header.cf;
        if (cf == LV_COLOR_FORMAT_RAW) {
            res = jpeg_decoder_info(decoder, image_src, header);
            if (res != LV_RESULT_OK)
                res = png_decoder_info(decoder, image_src, header);
#if LVGL_VERSION_MINOR >= 5
        } else if (cf == LV_COLOR_FORMAT_A8) {
            lv_img_dsc_t *img_dsc = (lv_img_dsc_t *)image_src;
            header->w = img_dsc->header.w;
            header->h = img_dsc->header.h;
            header->cf = cf;
            header->flags |= LV_IMAGE_FLAGS_USER8;
            header->stride = ALIGN_16B(header->w);
            res = LV_RESULT_OK;
#endif
        }
    }

    return res;
}

struct ext_frame_allocator {
    struct frame_allocator base;
    struct mpp_frame* frame;
};

static int alloc_frame_buffer(struct frame_allocator *p, struct mpp_frame* frame,
                              int width, int height, enum mpp_pixel_format format)
{
    struct ext_frame_allocator* impl = (struct ext_frame_allocator*)p;

    memcpy(frame, impl->frame, sizeof(struct mpp_frame));
    return 0;
}

static int free_frame_buffer(struct frame_allocator *p, struct mpp_frame *frame)
{
    return 0;
}

static int close_allocator(struct frame_allocator *p)
{
    struct ext_frame_allocator* impl = (struct ext_frame_allocator*)p;

    free(impl);

    return 0;
}

static struct alloc_ops def_ops = {
    .alloc_frame_buffer = alloc_frame_buffer,
    .free_frame_buffer = free_frame_buffer,
    .close_allocator = close_allocator,
};

static struct frame_allocator* open_allocator(struct mpp_frame* frame)
{
    struct ext_frame_allocator* impl = (struct ext_frame_allocator*)malloc(sizeof(struct ext_frame_allocator));

    if(impl == NULL) {
        return NULL;
    }

    memset(impl, 0, sizeof(struct ext_frame_allocator));

    impl->frame = frame;
    impl->base.ops = &def_ops;
    return &impl->base;
}

static void frame_buf_free(mpp_decoder_data_t *mpp_data)
{
    int i;
    for (i = 0; i < 3; i++) {
        if (mpp_data->data[i] != MAP_FAILED && mpp_data->data[i]) {
            dmabuf_munmap((unsigned char*)mpp_data->data[i], mpp_data->size[i]);
            mpp_data->data[i] = NULL;
            dmabuf_free(mpp_data->dec_buf.fd[i]);
        }
    }
}

static lv_result_t frame_buf_alloc(mpp_decoder_data_t *mpp_data, struct mpp_buf *alloc_buf,
                                   int *size, uint32_t cf)
{
    int i;
    int data_size = 0;
    int dma_fd = dmabuf_device_open();
    for (i = 0; i < 3; i++) {
        if (size[i]) {
            alloc_buf->fd[i] = dmabuf_alloc(dma_fd, size[i]);
            if (alloc_buf->fd[i] < 0) {
                goto alloc_error;
            } else {
                mpp_data->dec_buf.fd[i] = alloc_buf->fd[i];
                ioctl(mpp_data->dec_buf.fd[i], DMA_BUF_IOCTL_GET_PHY_ADDR, &mpp_data->dec_buf.phy_addr[i]);
                mpp_data->data[i] = dmabuf_mmap(alloc_buf->fd[i], size[i]);
                if (mpp_data->data[i] == MAP_FAILED) {
                    goto alloc_error;
                }
                mpp_data->size[i] = size[i];
                data_size += size[i];
            }
        }
    }

    mpp_data->dec_buf.size.width = alloc_buf->size.width;
    mpp_data->dec_buf.size.height = alloc_buf->size.height;
#if LVGL_VERSION_MINOR >= 5
    mpp_data->dec_buf.format = alloc_buf->format;
#endif

    mpp_data->decoded.header.w = alloc_buf->size.width;
    mpp_data->decoded.header.h = alloc_buf->size.height;
    mpp_data->decoded.header.cf = cf;
    mpp_data->decoded.header.magic = LV_IMAGE_HEADER_MAGIC;

    // means aic mpp buffer
    mpp_data->decoded.header.flags = LV_IMAGE_FLAGS_USER8;

    if (lv_fmt_is_yuv(cf)) {
        mpp_data->dec_buf.stride[0] = alloc_buf->stride[0];
        mpp_data->dec_buf.stride[1] = alloc_buf->stride[1];
        mpp_data->dec_buf.stride[2] = alloc_buf->stride[2];
        mpp_data->decoded.data =(uint8_t *)(&mpp_data->dec_buf);
        mpp_data->decoded.data_size = data_size;
        mpp_data->decoded.unaligned_data = (uint8_t *)(&mpp_data->dec_buf);
    } else {
        mpp_data->dec_buf.stride[0] = alloc_buf->stride[0];
        mpp_data->decoded.header.stride = alloc_buf->stride[0];
        mpp_data->decoded.data =(uint8_t *)mpp_data->data[0];
        mpp_data->decoded.data_size = size[0];
        mpp_data->decoded.unaligned_data = mpp_data->data[0];
    }
    lv_mpp_dec_set_buf_handlers(&mpp_data->decoded);

    dmabuf_device_close(dma_fd);
    return LV_RESULT_OK;
alloc_error:
    dmabuf_device_close(dma_fd);
    frame_buf_free(mpp_data);
    return LV_RESULT_INVALID;
}

static void set_frame_buf_size(struct mpp_frame *frame, int *buf_size, int size_shift)
{
    int height_align;
    int width = frame->buf.size.width;
    int height = frame->buf.size.height;

    if (size_shift > 0) {
        height_align = ALIGN_16B(ALIGN_16B(height) >> size_shift);
        frame->buf.size.width =  width >> size_shift;
        frame->buf.size.height = height >> size_shift;
    } else {
        height_align = ALIGN_16B(height);
    }

    switch (frame->buf.format) {
    case MPP_FMT_YUV420P:
        if (size_shift > 0)
            frame->buf.stride[0] =  ALIGN_16B(ALIGN_16B(width) >> size_shift);
        else
            frame->buf.stride[0] =  ALIGN_16B(width);

        frame->buf.stride[1] =  frame->buf.stride[0] >> 1;
        frame->buf.stride[2] =  frame->buf.stride[0] >> 1;
        buf_size[0] = frame->buf.stride[0] * height_align;
        buf_size[1] = frame->buf.stride[1] * (height_align >> 1);
        buf_size[2] = frame->buf.stride[2] * (height_align >> 1);
        break;
    case MPP_FMT_YUV422P:
        if (size_shift > 0)
            frame->buf.stride[0] =  ALIGN_16B(ALIGN_16B(width) >> size_shift);
        else
            frame->buf.stride[0] =  ALIGN_16B(width);

        frame->buf.stride[1] =  frame->buf.stride[0] >> 1;
        frame->buf.stride[2] =  frame->buf.stride[0] >> 1;
        buf_size[0] = frame->buf.stride[0] * height_align;
        buf_size[1] = frame->buf.stride[1] * height_align;
        buf_size[2] = frame->buf.stride[2] * height_align;
        break;
    case MPP_FMT_YUV444P:
        if (size_shift > 0)
            frame->buf.stride[0] =  ALIGN_16B(ALIGN_16B(width) >> size_shift);
        else
            frame->buf.stride[0] =  ALIGN_16B(width);

        frame->buf.stride[1] =  frame->buf.stride[0];
        frame->buf.stride[2] =  frame->buf.stride[0];
        buf_size[0] = frame->buf.stride[0] * height_align;
        buf_size[1] = frame->buf.stride[1] * height_align;
        buf_size[2] = frame->buf.stride[2] * height_align;
        break;
    case MPP_FMT_RGB_565:
        if (size_shift > 0)
            frame->buf.stride[0] =  ALIGN_16B(ALIGN_16B(width) >> size_shift) * 2;
        else
            frame->buf.stride[0] =  ALIGN_16B(width) * 2;

        buf_size[0] = frame->buf.stride[0] * height_align;
#if USE_DRM
        /* fbdev has no break here: it falls through and recomputes as RGB888 */
        break;
#endif
    case MPP_FMT_RGB_888:
        if (size_shift > 0)
            frame->buf.stride[0] =  ALIGN_16B(ALIGN_16B(width) >> size_shift) * 3;
        else
            frame->buf.stride[0] =  ALIGN_16B(width) * 3;

        buf_size[0] = frame->buf.stride[0] * height_align;
        break;
    case MPP_FMT_ARGB_8888:
        if (size_shift > 0) {
            frame->buf.stride[0] =  ALIGN_16B(ALIGN_16B(width) >> size_shift) * 4;
            buf_size[0] = frame->buf.stride[0] * height_align;
        } else {
            frame->buf.stride[0] =  ALIGN_16B(width * 4);
            buf_size[0] = frame->buf.stride[0] * height;
        }
        break;
#if LVGL_VERSION_MINOR >= 5
    case MPP_FMT_A8:
        frame->buf.stride[0] = ALIGN_16B(width);
        buf_size[0] = frame->buf.stride[0] * height_align;
        break;
#endif
    default:
        LV_LOG_ERROR("unsupported format:%d", frame->buf.format);
        break;
    }
}

#if LVGL_VERSION_MINOR >= 5
/**
 * Extend A1/2/4 to A8 with interpolation to reduce rounding error.
 */
static inline uint8_t bit_extend(uint8_t value, uint8_t bpp)
{
    if(value == 0) return 0;

    uint8_t res = value;
    uint8_t bpp_now = bpp;
    while(bpp_now < 8) {
        res |= value << (8 - bpp_now);
        bpp_now += bpp;
    };

    return res;
}

static lv_result_t decode_a8_to_dmabuf(lv_image_decoder_t *decoder, lv_image_decoder_dsc_t *dsc)
{
    LV_UNUSED(decoder);
    lv_result_t res = LV_RESULT_OK;
    mpp_decoder_data_t *mpp_data = NULL;
    struct mpp_buf buf;
    int buf_size[3] = {0};
    int width = dsc->header.w;
    int height = dsc->header.h;
    lv_color_format_t cf = dsc->header.cf;

    mpp_data = (mpp_decoder_data_t *)lv_malloc_zeroed(sizeof(mpp_decoder_data_t));
    CHECK_PTR(mpp_data);

    lv_memzero(&buf, sizeof(buf));
    buf.size.width = width;
    buf.size.height = height;
    buf.format = MPP_FMT_A8;
    buf.buf_type = MPP_DMA_BUF_FD;
    buf.stride[0] = ALIGN_16B(width);

    buf_size[0] = buf.stride[0] * ALIGN_16B(height);

    CHECK_RET(frame_buf_alloc(mpp_data, &buf, buf_size, LV_COLOR_FORMAT_A8), LV_RESULT_OK);

    if(cf != LV_COLOR_FORMAT_A8) {
        res = LV_RESULT_INVALID;
        goto out;
    }

    if(dsc->src_type == LV_IMAGE_SRC_VARIABLE) {
        lv_image_dsc_t *img_dsc = (lv_image_dsc_t *)dsc->src;
        const uint8_t *src_data = img_dsc->data;
        int src_stride = img_dsc->header.stride;

        CHECK_PTR(src_data);

        for(int y = 0; y < height; y++) {
            memcpy(mpp_data->data[0] + y * buf.stride[0],
                   src_data + y * src_stride,
                   width);
        }
    } else if (dsc->src_type == LV_IMAGE_SRC_FILE) {
        struct lv_stream_t stream;
        lv_fs_res_t fs_res;
        uint32_t read_num;

        fs_res = lv_aic_stream_open(&stream, dsc->src);
        if(fs_res != LV_FS_RES_OK) {
            res = LV_RESULT_INVALID;
            goto out;
        }

        fs_res = lv_aic_stream_seek(&stream, sizeof(lv_image_header_t), SEEK_CUR);
        if(fs_res != LV_FS_RES_OK) {
            lv_aic_stream_close(&stream);
            res = LV_RESULT_INVALID;
            goto out;
        }

        for(int y = 0; y < height; y++) {
            fs_res = lv_aic_stream_read(&stream, mpp_data->data[0] + y * buf.stride[0],
                                        width, &read_num);
            if(fs_res != LV_FS_RES_OK || read_num != (uint32_t)width) {
                lv_aic_stream_close(&stream);
                res = LV_RESULT_INVALID;
                goto out;
            }
        }

        lv_aic_stream_close(&stream);
    } else {
        res = LV_RESULT_INVALID;
        goto out;
    }

    mpp_data->dec_buf.crop_en = 1;
    mpp_data->dec_buf.crop.x = 0;
    mpp_data->dec_buf.crop.y = 0;
    mpp_data->dec_buf.crop.width = width;
    mpp_data->dec_buf.crop.height = height;
    mpp_data->dec_buf.buf_type = MPP_PHY_ADDR;

    dsc->decoded = &mpp_data->decoded;

#if LV_CACHE_DEF_SIZE > 0
    if(!dsc->args.no_cache) {
        mpp_cache_t *mpp_cache = (mpp_cache_t *)decoder->user_data;
        if(image_cache_check(mpp_cache)) {
            lv_image_cache_data_t search_key;
            search_key.src_type = dsc->src_type;
            search_key.src = dsc->src;
            search_key.slot.size = dsc->decoded->data_size;
            mpp_data->cached = true;
            lv_cache_entry_t *cache_entry = lv_image_decoder_add_to_cache(decoder, &search_key, dsc->decoded, mpp_data);
            CHECK_PTR(cache_entry);
            dsc->cache_entry = cache_entry;
            lv_mutex_lock(&mpp_cache->lock);
            mpp_cache->cache_num++;
            lv_mutex_unlock(&mpp_cache->lock);
        }
    }
#endif

out:
    if(res == LV_RESULT_INVALID) {
        dsc->decoded = NULL;
        if(mpp_data) {
            frame_buf_free(mpp_data);
            lv_free(mpp_data);
        }
    }

    return res;
}
#endif

static inline bool image_cache_check(mpp_cache_t *mpp_cache)
{
#if LV_CACHE_IMG_NUM_LIMIT == 0
    return true;
#else
    if (mpp_cache->cache_num < mpp_cache->max_num) {
        return true;
    } else {
        if (lv_drop_one_cached_image())
            return true;
        else
            return false;
    }
#endif
}

static lv_result_t lv_mpp_dec_open(lv_image_decoder_t *decoder, lv_image_decoder_dsc_t *dsc)
{
    lv_result_t res = LV_RESULT_OK;
    uint32_t file_len = 0;
    struct lv_stream_t stream;
    struct mpp_packet packet;
    int width = 0;
    int height = 0;
    enum mpp_codec_type type = MPP_CODEC_VIDEO_DECODER_PNG;
    char* ptr = NULL;
    struct decode_config config = { 0 };
    int buf_size[3] = { 0 };
    struct mpp_decoder *dec = NULL;
    struct frame_allocator *allocator = NULL;

#if LVGL_VERSION_MINOR >= 5
    /* the placeholder file only satisfies the decoder pre-open; there is nothing to decode */
    if (lv_image_src_get_type(dsc->src) == LV_IMAGE_SRC_FILE &&
        lv_mpp_dec_suffix_is(strrchr(dsc->src, '.'), ".fake", 5))
        return LV_RESULT_INVALID;

    if(dsc->header.cf == LV_COLOR_FORMAT_A8) {
        return decode_a8_to_dmabuf(decoder, dsc);
    }
#endif

    if (lv_aic_stream_open(&stream, dsc->src) != LV_FS_RES_OK)
        return LV_RESULT_INVALID;

    mpp_decoder_data_t *mpp_data = (mpp_decoder_data_t *)lv_malloc_zeroed(sizeof(mpp_decoder_data_t));
    CHECK_PTR(mpp_data);

    width = dsc->header.w;
    height = dsc->header.h;
    config.pix_fmt = lv_fmt_to_mpp_fmt(dsc->header.cf);

    if (lv_image_src_get_type(dsc->src) == LV_IMAGE_SRC_FILE) {
        ptr = strrchr(dsc->src, '.');
        if (image_suffix_is_jpg(ptr))
            type = MPP_CODEC_VIDEO_DECODER_MJPEG;

    } else if (lv_image_src_get_type(dsc->src) == LV_IMAGE_SRC_VARIABLE) {
        res = check_jpeg_soi(&stream);
        if (res == LV_RESULT_OK) {
            type = MPP_CODEC_VIDEO_DECODER_MJPEG;
        } else {
            lv_aic_stream_reset(&stream);
            res = check_png_sig(&stream);
            CHECK_RET(res, LV_RESULT_OK);
        }
        lv_aic_stream_reset(&stream);
    }

    lv_aic_stream_get_size(&stream, &file_len);
    dec = mpp_decoder_create(type);
    CHECK_PTR(dec);

    config.bitstream_buffer_size = (file_len + 1023) & (~1023);
    config.extra_frame_num = 0;
    config.packet_count = 1;

    struct mpp_frame dec_frame;
    memset(&dec_frame, 0, sizeof(struct mpp_frame));
    dec_frame.buf.size.width = width;
    dec_frame.buf.size.height = height;
    dec_frame.buf.format = config.pix_fmt;
    dec_frame.buf.buf_type = MPP_DMA_BUF_FD;

    int size_shift = 0;
#if defined(MPP_JPEG_DEC_OUT_SIZE_LIMIT_ENABLE)
    if (type == MPP_CODEC_VIDEO_DECODER_MJPEG)
        size_shift = dsc->header.reserved_2;
#endif
    set_frame_buf_size(&dec_frame, buf_size, 0);
    if (size_shift > 0) {
        struct mpp_scale_ratio scale;
        scale.hor_scale = size_shift;
        scale.ver_scale = size_shift;
        mpp_decoder_control(dec, MPP_DEC_INIT_CMD_SET_SCALE, &scale);
    }

    CHECK_RET(frame_buf_alloc(mpp_data, &dec_frame.buf, buf_size, dsc->header.cf), LV_RESULT_OK);

    // allocator will be released in decoder
    allocator = open_allocator(&dec_frame);
    CHECK_PTR(allocator);

    mpp_decoder_control(dec, MPP_DEC_INIT_CMD_SET_EXT_FRAME_ALLOCATOR, (void*)allocator);
    CHECK_RET(mpp_decoder_init(dec, &config), 0);
    memset(&packet, 0, sizeof(struct mpp_packet));
    mpp_decoder_get_packet(dec, &packet, file_len);

    uint32_t read_size = 0;
    lv_aic_stream_read(&stream, packet.data, file_len, &read_size);
    packet.size = file_len;
    packet.flag = PACKET_FLAG_EOS;

    mpp_decoder_put_packet(dec, &packet);
    CHECK_RET(mpp_decoder_decode(dec), 0);

    struct mpp_frame frame;
    memset(&frame, 0, sizeof(struct mpp_frame));
    mpp_decoder_get_frame(dec, &frame);
    mpp_decoder_put_frame(dec, &frame);

    mpp_data->dec_buf.crop_en = 1;
    if (frame.buf.crop_en) {
        memcpy(&mpp_data->dec_buf.crop, &frame.buf.crop, sizeof(struct mpp_rect));
    } else {
        mpp_data->dec_buf.crop.x = 0;
        mpp_data->dec_buf.crop.y = 0;
        mpp_data->dec_buf.crop.width = mpp_data->dec_buf.size.width;
        mpp_data->dec_buf.crop.height = mpp_data->dec_buf.size.height;
    }
    mpp_data->dec_buf.buf_type = MPP_PHY_ADDR;

    dsc->decoded = &mpp_data->decoded;

#if LV_CACHE_DEF_SIZE > 0
    if (!dsc->args.no_cache) {
        mpp_cache_t *mpp_cache = (mpp_cache_t *)decoder->user_data;
        if (image_cache_check(mpp_cache)) {
            lv_image_cache_data_t search_key;
            search_key.src_type = dsc->src_type;
            search_key.src = dsc->src;
            search_key.slot.size = dsc->decoded->data_size;
            mpp_data->cached = true;
            lv_cache_entry_t *cache_entry = lv_image_decoder_add_to_cache(decoder, &search_key, dsc->decoded, mpp_data);
            CHECK_PTR(cache_entry);
            dsc->cache_entry = cache_entry;
            lv_mutex_lock(&mpp_cache->lock);
            mpp_cache->cache_num++;
            lv_mutex_unlock(&mpp_cache->lock);
        }
    }
#endif

out:
    if (dec)
        mpp_decoder_destory(dec);

    if (res == LV_RESULT_INVALID) {
        dsc->decoded = NULL;
        if (mpp_data) {
            frame_buf_free(mpp_data);
            lv_free(mpp_data);
        }
    }

    lv_aic_stream_close(&stream);
    return res;
}

static void mpp_dec_data_release(mpp_decoder_data_t *decoder_data)
{
    if (decoder_data == NULL)
        return;

    frame_buf_free(decoder_data);
    lv_free(decoder_data);
}

static void lv_mpp_dec_close(lv_image_decoder_t *decoder, lv_image_decoder_dsc_t *dsc)
{
    mpp_decoder_data_t *mpp_data =  (mpp_decoder_data_t *)dsc->decoded;
    LV_UNUSED(decoder);

    if (!mpp_data->cached) {
        mpp_dec_data_release(mpp_data);
    } else {
        lv_mpp_dec_release_cache_entry(dsc);
    }

    return;
}

static void mpp_dec_cache_free_cb(void *node, void *user_data)
{
    LV_UNUSED(user_data);
    lv_image_cache_data_t *entry = (lv_image_cache_data_t *)node;

#if LVGL_VERSION_MINOR >= 5
    if (entry->decoder == mpp_dec) {
#endif
        mpp_cache_t *mpp_cache = (mpp_cache_t *)entry->decoder->user_data;

        if (mpp_cache && entry->user_data) {
            mpp_dec_data_release((mpp_decoder_data_t *)entry->user_data);
            lv_mutex_lock(&mpp_cache->lock);
            mpp_cache->cache_num--;
            lv_mutex_unlock(&mpp_cache->lock);
        }

        if (entry->src_type == LV_IMAGE_SRC_FILE)
            lv_free((void *)entry->src);
#if LVGL_VERSION_MINOR >= 5
    } else {
        lv_draw_buf_t *decoded = (lv_draw_buf_t *)entry->decoded;
        if (decoded && lv_draw_buf_has_flag(decoded, LV_IMAGE_FLAGS_ALLOCATED)) {
            lv_draw_buf_destroy(decoded);
        }

        if (entry->src_type == LV_IMAGE_SRC_FILE)
            lv_free((void *)entry->src);
    }
#endif
}

void lv_mpp_dec_init(void)
{
    lv_image_decoder_t *dec = lv_image_decoder_create();
    mpp_cache_t *mpp_cache = (mpp_cache_t *)lv_malloc_zeroed(sizeof(mpp_cache_t));

    lv_mpp_dec_set_decoder_name(dec);

    if (mpp_cache == NULL)
        return;

    mpp_cache->max_num = LV_CACHE_IMG_NUM;
    lv_mutex_init(&mpp_cache->lock);
    dec->user_data = mpp_cache;
    lv_image_decoder_set_info_cb(dec, lv_mpp_dec_info);
    lv_image_decoder_set_open_cb(dec, lv_mpp_dec_open);
    lv_image_decoder_set_close_cb(dec, lv_mpp_dec_close);

    lv_mpp_dec_set_cache_free_cb(dec, mpp_dec_cache_free_cb);
    mpp_dec = dec;
}

void lv_mpp_dec_deinit(void)
{
    lv_image_decoder_t * dec = NULL;
    while ((dec = lv_image_decoder_get_next(dec)) != NULL) {
        if (dec->info_cb == lv_mpp_dec_info) {
            mpp_cache_t *mpp_cache = (mpp_cache_t *)dec->user_data;
            lv_mutex_delete(&mpp_cache->lock);
            lv_free(dec->user_data);
            lv_image_decoder_delete(dec);
            break;
        }
    }
}

#if LV_CACHE_DEF_SIZE > 0
bool lv_drop_one_cached_image()
{
    lv_global_t *global = LV_GLOBAL_DEFAULT();
    if (global->inited)
        return lv_cache_evict_one(global->img_cache, NULL);
    else
        return false;
}
#endif

void lv_img_cache_set_size(uint16_t max_num)
{
    lv_image_cache_drop(NULL);
    if (mpp_dec) {
        mpp_cache_t *mpp_cache = (mpp_cache_t *)mpp_dec->user_data;
        mpp_cache->max_num = max_num;
    }
}

#else
void lv_img_cache_set_size(uint16_t max_num)
{
    LV_UNUSED(max_num);
}
#endif
