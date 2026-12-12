/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#include "display/drm/drmbackend.h"
#include "qdisplaydebug.h"
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <poll.h>
#include <errno.h>
#include <string.h>
#include <drm.h>
#include <drm_fourcc.h>

DrmBackend::DrmBackend()
    : m_fd(-1)
    , m_bufferMode(0)
{
}

DrmBackend::~DrmBackend()
{
    if (m_fd != -1) {
        for (DrmOutput &output : m_outputs) {
            restoreMode(&output - &m_outputs[0]);
            destroyBuffers(&output);
            if (output.blobId)
                drmModeDestroyPropertyBlob(m_fd, output.blobId);
            if (output.req)
                drmModeAtomicFree(output.req);
        }
        ::close(m_fd);
        m_fd = -1;
    }
}

bool DrmBackend::open(const QString &path)
{
    uint64_t hasDumbBuf = 0;
    DrmOutput output = {};
    QByteArray env;

    env = qgetenv("QT5_QDISPLAY_BUFFER_MODE");
    if (env == "1")
        m_bufferMode = 1;
    qdisplay_debug("DrmBackend: buffer mode=%d (0=double, 1=single)", m_bufferMode);

    m_fd = ::open(path.toLocal8Bit().constData(), O_RDWR | O_CLOEXEC);
    if (m_fd == -1) {
        qWarning("DrmBackend: Cannot open %s: %s", qPrintable(path), strerror(errno));
        return false;
    }

    if (drmGetCap(m_fd, DRM_CAP_DUMB_BUFFER, &hasDumbBuf) == -1 || !hasDumbBuf) {
        qWarning("DrmBackend: Dumb buffer not supported");
        ::close(m_fd);
        m_fd = -1;
        return false;
    }

    // Set atomic modeset capability
    if (drmSetClientCap(m_fd, DRM_CLIENT_CAP_ATOMIC, 1) < 0) {
        qWarning("DrmBackend: Atomic modeset not supported");
        ::close(m_fd);
        m_fd = -1;
        return false;
    }

    // Discover outputs
    if (!findConnector(&output)) {
        ::close(m_fd);
        m_fd = -1;
        return false;
    }

    // Find primary plane
    if (!findPlane(&output)) {
        qWarning("DrmBackend: No primary plane found");
        if (output.savedCrtc)
            drmModeFreeCrtc(output.savedCrtc);
        ::close(m_fd);
        m_fd = -1;
        return false;
    }

    // Create mode blob
    if (drmModeCreatePropertyBlob(m_fd, &output.mode, sizeof(output.mode),
                                   &output.blobId)) {
        qWarning("DrmBackend: Failed to create mode blob");
        if (output.savedCrtc)
            drmModeFreeCrtc(output.savedCrtc);
        ::close(m_fd);
        m_fd = -1;
        return false;
    }

    m_outputs.append(output);

    // Create framebuffers
    for (int i = 0; i < m_outputs.count(); ++i) {
        if (!createFramebuffers(&m_outputs[i])) {
            qWarning("DrmBackend: Failed to create framebuffers");
            goto err_cleanup;
        }
    }

    qdisplay_debug("DrmBackend: opened %s, %dx%d, plane=%u, %d output(s), buffers=%d",
           qPrintable(path), m_outputs[0].size().width(),
           m_outputs[0].size().height(), m_outputs[0].planeId,
           m_outputs.count(), bufferCount(0));

    return true;

err_cleanup:
    if (!m_outputs.isEmpty()) {
        DrmOutput &out = m_outputs[0];
        if (out.savedCrtc)
            drmModeFreeCrtc(out.savedCrtc);
        if (out.blobId)
            drmModeDestroyPropertyBlob(m_fd, out.blobId);
        destroyBuffers(&out);
    }
    m_outputs.clear();
    ::close(m_fd);
    m_fd = -1;
    return false;
}

void DrmBackend::close()
{
    for (DrmOutput &output : m_outputs) {
        restoreMode(&output - &m_outputs[0]);
        destroyBuffers(&output);
        if (output.blobId)
            drmModeDestroyPropertyBlob(m_fd, output.blobId);
        if (output.req)
            drmModeAtomicFree(output.req);
    }
    m_outputs.clear();

    if (m_fd != -1) {
        ::close(m_fd);
        m_fd = -1;
    }
}

uint32_t DrmBackend::defaultDrmFormat()
{
    return DRM_FORMAT_ARGB8888;
}

QImage::Format DrmBackend::imageFormatForDrm(uint32_t drmFormat)
{
    switch (drmFormat) {
    case DRM_FORMAT_XRGB8888:
    case DRM_FORMAT_XBGR8888:
        return QImage::Format_RGB32;
    case DRM_FORMAT_ARGB8888:
    case DRM_FORMAT_ABGR8888:
        return QImage::Format_ARGB32;
    case DRM_FORMAT_RGB565:
    case DRM_FORMAT_BGR565:
        return QImage::Format_RGB16;
    default:
        return QImage::Format_RGB32;
    }
}

int DrmBackend::depthForDrmFormat(uint32_t drmFormat)
{
    switch (drmFormat) {
    case DRM_FORMAT_RGB565:
    case DRM_FORMAT_BGR565:
        return 16;
    case DRM_FORMAT_XRGB8888:
    case DRM_FORMAT_XBGR8888:
        return 24;
    default:
        return 32;
    }
}

int DrmBackend::exportDmaBuf(uint32_t handle) const
{
    int fd;

    if (drmPrimeHandleToFD(m_fd, handle, DRM_CLOEXEC, &fd) < 0) {
        qWarning("DrmBackend: drmPrimeHandleToFD failed: %s", strerror(errno));
        return -1;
    }
    return fd;
}

// --- DisplayBackend interface ---

bool DrmBackend::init()
{
    if (!open(QStringLiteral("/dev/dri/card0"))) {
        qWarning("DrmBackend: Failed to open DRM device");
        return false;
    }

    // Start before setMode(): the modeset commit below is blocking and
    // needs no event, but the waiter must be ready for the first swap.
    if (!m_flipWaiter.start(flipWait, this)) {
        qWarning("DrmBackend: failed to start flip waiter thread");
        cleanup();
        return false;
    }

    for (int i = 0; i < outputCount(); ++i) {
        if (!setMode(i)) {
            qWarning("DrmBackend: Failed to set mode for output %d", i);
            cleanup();
            return false;
        }
    }

    return true;
}

void DrmBackend::cleanup()
{
    // Stop the waiter thread before closing the fd it may be polling on.
    m_flipWaiter.stop();

    for (int i = 0; i < outputCount(); ++i)
        restoreMode(i);
    close();
}

QImage::Format DrmBackend::screenFormat(int idx) const
{
    Q_UNUSED(idx)
    return imageFormatForDrm(defaultDrmFormat());
}

int DrmBackend::screenDepth(int idx) const
{
    Q_UNUSED(idx)
    return depthForDrmFormat(defaultDrmFormat());
}

QSizeF DrmBackend::screenPhysicalSize(int idx) const
{
    // Assume 100 DPI: mm = pixels * 254 / 1000. A value of 0 causes
    // QFont metrics to overflow.
    return QSizeF(m_outputs[idx].mode.hdisplay * 254 / 1000,
                  m_outputs[idx].mode.vdisplay * 254 / 1000);
}

void *DrmBackend::bufferMap(int idx)
{
    DrmOutput *out = &m_outputs[idx];
    return out->bufs[out->backBuf].map;
}

uint32_t DrmBackend::bufferPitch(int idx) const
{
    const DrmOutput *out = &m_outputs[idx];
    return out->bufs[out->backBuf].pitch;
}

int DrmBackend::bufferDmaFd(int idx) const
{
    DrmOutput *out = const_cast<DrmOutput *>(&m_outputs[idx]);
    DrmBuffer &buf = out->bufs[out->backBuf];
    if (buf.dmaFd < 0 && buf.handle)
        buf.dmaFd = exportDmaBuf(buf.handle);
    return buf.dmaFd;
}

static uint32_t getPropId(int fd, uint32_t objId, uint32_t objType, const char *name)
{
    drmModeObjectProperties *props;
    drmModePropertyRes *prop;
    bool match;
    uint32_t id;

    props = drmModeObjectGetProperties(fd, objId, objType);
    if (!props) return 0;
    for (uint32_t i = 0; i < props->count_props; i++) {
        prop = drmModeGetProperty(fd, props->props[i]);
        if (!prop) continue;
        match = (strncmp(prop->name, name, strlen(name) + 1) == 0);
        id = prop->prop_id;
        drmModeFreeProperty(prop);
        if (match) {
            drmModeFreeObjectProperties(props);
            return id;
        }
    }
    drmModeFreeObjectProperties(props);
    return 0;
}

bool DrmBackend::findConnector(DrmOutput *output)
{
    drmModeRes *res;
    drmModeConnector *conn = nullptr;
    drmModeEncoder *enc = nullptr;

    res = drmModeGetResources(m_fd);
    if (!res) {
        qWarning("DrmBackend: Failed to get DRM resources");
        return false;
    }
    for (int i = 0; i < res->count_connectors; i++) {
        conn = drmModeGetConnector(m_fd, res->connectors[i]);
        if (!conn) continue;
        if (conn->connection == DRM_MODE_CONNECTED && conn->count_modes > 0)
            break;
        drmModeFreeConnector(conn);
        conn = nullptr;
    }

    if (!conn) {
        qWarning("DrmBackend: No connected connector found");
        drmModeFreeResources(res);
        return false;
    }

    output->connId = conn->connector_id;
    memcpy(&output->mode, &conn->modes[0], sizeof(drmModeModeInfo));

    if (conn->encoder_id) {
        enc = drmModeGetEncoder(m_fd, conn->encoder_id);
    } else {
        for (int i = 0; i < res->count_encoders; i++) {
            enc = drmModeGetEncoder(m_fd, res->encoders[i]);
            if (!enc) continue;
            if (enc->possible_crtcs & (1 << 0)) break;
            drmModeFreeEncoder(enc);
            enc = nullptr;
        }
    }

    if (!enc) {
        qWarning("DrmBackend: No encoder found");
        drmModeFreeConnector(conn);
        drmModeFreeResources(res);
        return false;
    }

    output->encId = enc->encoder_id;
    output->crtcId = enc->crtc_id;
    output->crtcIdx = 0;
    for (int i = 0; i < res->count_crtcs; i++) {
        if (res->crtcs[i] == output->crtcId) {
            output->crtcIdx = i;
            break;
        }
    }

    output->savedCrtc = drmModeGetCrtc(m_fd, output->crtcId);

    // Cache property IDs for atomic commits
    output->propConnCrtcId = getPropId(m_fd, output->connId,
                                        DRM_MODE_OBJECT_CONNECTOR, "CRTC_ID");
    output->propModeId = getPropId(m_fd, output->crtcId,
                                    DRM_MODE_OBJECT_CRTC, "MODE_ID");
    output->propActive = getPropId(m_fd, output->crtcId,
                                    DRM_MODE_OBJECT_CRTC, "ACTIVE");

    qdisplay_debug("DrmBackend: connector=%u encoder=%u crtc=%u mode=%dx%d",
           output->connId, output->encId, output->crtcId,
           output->mode.hdisplay, output->mode.vdisplay);

    drmModeFreeEncoder(enc);
    drmModeFreeConnector(conn);
    drmModeFreeResources(res);

    return true;
}

bool DrmBackend::findPlane(DrmOutput *output)
{
    drmModePlaneResPtr planes;
    drmModePlanePtr p;
    drmModeObjectProperties *props;
    drmModePropertyRes *prop;

    planes = drmModeGetPlaneResources(m_fd);
    if (!planes) return false;

    for (uint32_t i = 0; i < planes->count_planes; i++) {
        p = drmModeGetPlane(m_fd, planes->planes[i]);
        if (!p) continue;
        if (!(p->possible_crtcs & (1 << output->crtcIdx))) {
            drmModeFreePlane(p);
            continue;
        }

        props = drmModeObjectGetProperties(
            m_fd, p->plane_id, DRM_MODE_OBJECT_PLANE);
        if (!props) {
            drmModeFreePlane(p);
            continue;
        }

        for (uint32_t j = 0; j < props->count_props; j++) {
            prop = drmModeGetProperty(m_fd, props->props[j]);
            if (prop && strncmp(prop->name, "type", 5) == 0
                && props->prop_values[j] == DRM_PLANE_TYPE_PRIMARY) {
                output->planeId = p->plane_id;
                drmModeFreeProperty(prop);
                drmModeFreeObjectProperties(props);
                drmModeFreePlane(p);
                drmModeFreePlaneResources(planes);

                // Cache plane property IDs
                output->propFbId   = getPropId(m_fd, output->planeId,
                                                DRM_MODE_OBJECT_PLANE, "FB_ID");
                output->propCrtcId = getPropId(m_fd, output->planeId,
                                                DRM_MODE_OBJECT_PLANE, "CRTC_ID");
                output->propSrcX  = getPropId(m_fd, output->planeId,
                                                DRM_MODE_OBJECT_PLANE, "SRC_X");
                output->propSrcY  = getPropId(m_fd, output->planeId,
                                                DRM_MODE_OBJECT_PLANE, "SRC_Y");
                output->propSrcW  = getPropId(m_fd, output->planeId,
                                                DRM_MODE_OBJECT_PLANE, "SRC_W");
                output->propSrcH  = getPropId(m_fd, output->planeId,
                                                DRM_MODE_OBJECT_PLANE, "SRC_H");
                output->propCrtcX = getPropId(m_fd, output->planeId,
                                                DRM_MODE_OBJECT_PLANE, "CRTC_X");
                output->propCrtcY = getPropId(m_fd, output->planeId,
                                                DRM_MODE_OBJECT_PLANE, "CRTC_Y");
                output->propCrtcW = getPropId(m_fd, output->planeId,
                                                DRM_MODE_OBJECT_PLANE, "CRTC_W");
                output->propCrtcH = getPropId(m_fd, output->planeId,
                                                DRM_MODE_OBJECT_PLANE, "CRTC_H");
                return true;
            }
            if (prop) drmModeFreeProperty(prop);
        }
        drmModeFreeObjectProperties(props);
        drmModeFreePlane(p);
    }

    drmModeFreePlaneResources(planes);
    return false;
}

bool DrmBackend::createOneBuffer(DrmOutput *output, int idx, const QSize &size)
{
    struct drm_mode_create_dumb creq;
    struct drm_mode_map_dumb mreq;
    DrmBuffer &buf = output->bufs[idx];
    uint32_t handles[4];
    uint32_t strides[4];
    uint32_t offsets[4] = { 0 };
    uint32_t fmt;

    memset(&creq, 0, sizeof(creq));
    creq.width = size.width();
    creq.height = size.height();
    creq.bpp = 32;

    if (drmIoctl(m_fd, DRM_IOCTL_MODE_CREATE_DUMB, &creq) == -1) {
        qWarning("DrmBackend: Failed to create dumb buffer: %s", strerror(errno));
        return false;
    }

    buf.handle = creq.handle;
    buf.pitch = creq.pitch;
    buf.size = creq.size;

    handles[0] = buf.handle;
    strides[0] = buf.pitch;
    handles[1] = handles[2] = handles[3] = 0;
    strides[1] = strides[2] = strides[3] = 0;
    fmt = defaultDrmFormat();

    if (drmModeAddFB2(m_fd, size.width(), size.height(), fmt,
                      handles, strides, offsets, &buf.fbId, 0) == -1) {
        qWarning("DrmBackend: Failed to add FB: %s", strerror(errno));
        goto err_destroy;
    }

    memset(&mreq, 0, sizeof(mreq));
    mreq.handle = buf.handle;
    if (drmIoctl(m_fd, DRM_IOCTL_MODE_MAP_DUMB, &mreq) == -1) {
        qWarning("DrmBackend: Failed to map dumb buffer: %s", strerror(errno));
        goto err_rm_fb;
    }

    buf.map = mmap(0, buf.size, PROT_READ | PROT_WRITE, MAP_SHARED,
                   m_fd, mreq.offset);
    if (buf.map == MAP_FAILED) {
        qWarning("DrmBackend: mmap failed: %s", strerror(errno));
        goto err_rm_fb;
    }

    memset(buf.map, 0, buf.size);
    return true;

err_rm_fb:
    drmModeRmFB(m_fd, buf.fbId);
    buf.fbId = 0;
err_destroy:
    destroyDumbBuffer(buf.handle);
    buf.handle = 0;
    return false;
}

void DrmBackend::destroyDumbBuffer(uint32_t handle)
{
    struct drm_mode_destroy_dumb dreq;

    memset(&dreq, 0, sizeof(dreq));
    dreq.handle = handle;
    drmIoctl(m_fd, DRM_IOCTL_MODE_DESTROY_DUMB, &dreq);
}

bool DrmBackend::createFramebuffers(DrmOutput *output)
{
    QSize size = output->size();
    for (int i = 0; i < bufferCount(0); ++i)
        output->bufs[i] = DrmBuffer();
    for (int i = 0; i < bufferCount(0); ++i) {
        if (!createOneBuffer(output, i, size))
            return false;
    }
    output->backBuf = 0;
    return true;
}

void DrmBackend::destroyBuffers(DrmOutput *output)
{
    DrmBuffer *buf;

    for (int i = 0; i < bufferCount(0); ++i) {
        buf = &output->bufs[i];
        if (buf->map && buf->map != MAP_FAILED)
            munmap(buf->map, buf->size);
        if (buf->dmaFd >= 0)
            ::close(buf->dmaFd);
        if (buf->fbId)
            drmModeRmFB(m_fd, buf->fbId);
        if (buf->handle)
            destroyDumbBuffer(buf->handle);
        buf->handle = 0;
        buf->map = nullptr;
        buf->dmaFd = -1;
    }
}

bool DrmBackend::setMode(int outputIdx)
{
    DrmOutput &output = m_outputs[outputIdx];
    qdisplay_debug("DrmBackend: setMode (atomic MODESET) crtc=%u plane=%u fb=%u",
           output.crtcId, output.planeId, output.bufs[0].fbId);
    // Blocking commit: returns only after the mode set has been
    // applied, so the plugin can report the screen as up right away.
    return atomicCommit(&output, output.bufs[0].fbId, true);
}

void DrmBackend::restoreMode(int outputIdx)
{
    DrmOutput &output = m_outputs[outputIdx];
    if (output.savedCrtc) {
        drmModeSetCrtc(m_fd, output.savedCrtc->crtc_id,
                       output.savedCrtc->buffer_id,
                       output.savedCrtc->x, output.savedCrtc->y,
                       &output.connId, 1, &output.savedCrtc->mode);
        drmModeFreeCrtc(output.savedCrtc);
        output.savedCrtc = nullptr;
    }
}

void DrmBackend::pageFlipHandler(int fd, unsigned int sequence,
                                    unsigned int tv_sec, unsigned int tv_usec,
                                    void *user_data)
{
    Q_UNUSED(fd)
    Q_UNUSED(sequence)
    Q_UNUSED(tv_sec)
    Q_UNUSED(tv_usec)

    DrmOutput *output = static_cast<DrmOutput *>(user_data);
    output->flipDone.storeRelease(1);
    if (output->req) {
        drmModeAtomicFree(output->req);
        output->req = nullptr;
    }
}

void DrmBackend::swapBuffers(int outputIdx)
{
    if (m_bufferMode == 1) {
        Q_UNUSED(outputIdx)
        qdisplay_debug("DrmBackend: swapBuffers single-buf, no-op");
        return;
    }

    DrmOutput &output = m_outputs[outputIdx];

    // No wait here. The frame is complete (the engine waited for the
    // hardware that produced it) and the flip takes effect at the next
    // vblank on its own. The buffer it replaces stays on screen until
    // then, so the wait belongs where that buffer is written again:
    // waitBackBufferReady(), called before the next frame's copy.
    qdisplay_debug("DrmBackend: swapBuffers double-buf, flip to buf[%d]", output.backBuf);
    if (!atomicCommit(&output, output.bufs[output.backBuf].fbId, false)) {
        // -EBUSY: the previous flip is still in flight, which happens
        // when waitDone() gave up on its timeout. Keep backBuf -- this
        // buffer did not reach the screen, so the next frame paints it
        // again and retries, and the plugin's idea of what is displayed
        // stays in step with the kernel's. Same handling as the mpp_disp
        // backend.
        return;
    }
    output.backBuf = (output.backBuf + 1) % bufferCount(0);
}

void DrmBackend::waitBackBufferReady(int outputIdx)
{
    Q_UNUSED(outputIdx)

    if (m_bufferMode == 1)
        return;   // single buffer: nothing is ever scanned out of it

    // The buffer about to be written stopped being displayed when the
    // previous flip took effect at vblank. The blocking wait runs on the
    // FlipWaiter thread; here we only sleep on a condition variable,
    // bounded so a display that stopped signalling cannot hang the UI.
    m_flipWaiter.waitDone();
}

bool DrmBackend::atomicCommit(DrmOutput *output, uint32_t fbId, bool modeset)
{
    uint32_t flags;
    int ret;

    output->req = drmModeAtomicAlloc();
    if (!output->req) {
        qWarning("DrmBackend: drmModeAtomicAlloc failed");
        return false;
    }

    if (modeset) {
        // Connector: CRTC_ID
        drmModeAtomicAddProperty(output->req, output->connId,
                                  output->propConnCrtcId, output->crtcId);
        // CRTC: MODE_ID + ACTIVE
        drmModeAtomicAddProperty(output->req, output->crtcId,
                                  output->propModeId, output->blobId);
        drmModeAtomicAddProperty(output->req, output->crtcId,
                                  output->propActive, 1);
    }

    // Plane: FB_ID + CRTC_ID + geometry
    drmModeAtomicAddProperty(output->req, output->planeId,
                              output->propFbId, fbId);
    drmModeAtomicAddProperty(output->req, output->planeId,
                              output->propCrtcId, output->crtcId);
    drmModeAtomicAddProperty(output->req, output->planeId,
                              output->propSrcX, 0);
    drmModeAtomicAddProperty(output->req, output->planeId,
                              output->propSrcY, 0);
    drmModeAtomicAddProperty(output->req, output->planeId,
                              output->propSrcW,
                              (uint64_t)output->mode.hdisplay << 16);
    drmModeAtomicAddProperty(output->req, output->planeId,
                              output->propSrcH,
                              (uint64_t)output->mode.vdisplay << 16);
    drmModeAtomicAddProperty(output->req, output->planeId,
                              output->propCrtcX, 0);
    drmModeAtomicAddProperty(output->req, output->planeId,
                              output->propCrtcY, 0);
    drmModeAtomicAddProperty(output->req, output->planeId,
                              output->propCrtcW, output->mode.hdisplay);
    drmModeAtomicAddProperty(output->req, output->planeId,
                              output->propCrtcH, output->mode.vdisplay);

    if (modeset) {
        // Blocking modeset commit: the ioctl returns once the mode set
        // has been applied (commit_tail enables the output timing). No
        // page flip event is requested — the first modeset cannot rely
        // on one: the timing is off until this very commit completes,
        // so the CMDQ_FINISH interrupt that sends the event never
        // fires for it.
        flags = DRM_MODE_ATOMIC_ALLOW_MODESET;
    } else {
        flags = DRM_MODE_PAGE_FLIP_EVENT | DRM_MODE_ATOMIC_NONBLOCK;
    }

    output->flipDone.storeRelease(0);

    ret = drmModeAtomicCommit(m_fd, output->req, flags, output);
    if (ret) {
        qWarning("DrmBackend: drmModeAtomicCommit failed: %s", strerror(errno));
        drmModeAtomicFree(output->req);
        output->req = nullptr;
        return false;
    }

    if (modeset) {
        // Blocking commit: the kernel has consumed the request by the
        // time the ioctl returns.
        drmModeAtomicFree(output->req);
        output->req = nullptr;
    } else {
        // Non-blocking flip: the completion event is consumed by the
        // FlipWaiter thread; callers synchronize via waitDone(). The
        // req is freed by pageFlipHandler once the event arrives.
        m_flipWaiter.request();
    }
    return true;
}

void DrmBackend::flipWait(void *arg)
{
    DrmBackend *self = static_cast<DrmBackend *>(arg);
    struct pollfd pfd;
    pfd.fd = self->m_fd;
    pfd.events = POLLIN;
    pfd.revents = 0;

    drmEventContext evCtx;
    memset(&evCtx, 0, sizeof(evCtx));
    evCtx.version = DRM_EVENT_CONTEXT_VERSION;
    evCtx.page_flip_handler = pageFlipHandler;

    // Single-output assumption: the plugin creates one screen.
    DrmOutput *output = &self->m_outputs[0];
    while (!output->flipDone.loadAcquire()) {
        int ret = poll(&pfd, 1, 500);
        if (ret < 0 && errno == EINTR)
            continue;
        if (ret <= 0)
            break;
        drmHandleEvent(self->m_fd, &evCtx);
    }
}
