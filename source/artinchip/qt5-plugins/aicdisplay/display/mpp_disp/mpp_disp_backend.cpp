/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#include "display/mpp_disp/mpp_disp_backend.h"
#include "qdisplaydebug.h"
#include "mpp_disp.h"
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <errno.h>
#include <string.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <drm.h>

// dmabuf fd for a dumb buffer: exported on the first call, cached in
// *buf, closed by destroyBuffers().
static int exportFd(int drmFd, MppDispBuffer *buf);

MppDispBackend::MppDispBackend()
    : m_fd(-1)
    , m_bufferMode(0)
    , m_zpos(1)   // above the other layers, which stay at zpos 0
    , m_backBuf(0)
    , m_dev(nullptr)
    , m_output(nullptr)
    , m_layer(nullptr)
    , m_pendingEventFd(-1)
    , m_stopping(0)   // QAtomicInt's default constructor leaves it uninitialized
{
}

MppDispBackend::~MppDispBackend()
{
    cleanup();
}

bool MppDispBackend::init()
{
    QByteArray env;

    // cleanup() raises this; a fresh waiter thread must not see it set.
    m_stopping.storeRelease(0);

    env = qgetenv("QT5_QDISPLAY_BUFFER_MODE");
    if (env == "1")
        m_bufferMode = 1;

    env = qgetenv("QT5_QDISPLAY_MPP_DISP_ZPOS");
    if (!env.isEmpty())
        m_zpos = env.toInt();

    qdisplay_debug("MppDispBackend: buffer mode=%d (0=double, 1=single), zpos=%d",
           m_bufferMode, m_zpos);

    if (!openDrm()) {
        qWarning("MppDispBackend: failed to open DRM device");
        return false;
    }
    if (!probeScreen()) {
        qWarning("MppDispBackend: failed to probe screen mode");
        goto err_cleanup;
    }
    if (!createBuffers()) {
        qWarning("MppDispBackend: failed to allocate screen buffers");
        goto err_cleanup;
    }

    // Auto mode detection (NULL): IPC when mpp_disp_server is running
    // (S00display creates the socket), DIRECT otherwise. An explicit
    // path overrides: the server socket forces IPC, a DRM node forces
    // in-process commits.
    env = qgetenv("QT5_QDISPLAY_MPP_DISP_PATH");
    m_dev = mpp_disp_device_create(env.isEmpty() ? nullptr : env.constData());
    if (!m_dev) {
        qWarning("MppDispBackend: mpp_disp_device_create failed "
                 "(is mpp_disp_server running? see S00display)");
        goto err_cleanup;
    }
    m_output = mpp_disp_output_create(m_dev, MPP_DISP_FIRST_CRTC);
    if (!m_output) {
        qWarning("MppDispBackend: mpp_disp_output_create failed");
        goto err_cleanup;
    }
    m_layer = mpp_disp_layer_create(m_output);
    if (!m_layer) {
        qWarning("MppDispBackend: mpp_disp_layer_create failed");
        goto err_cleanup;
    }

    if (!m_flipWaiter.start(flipWait, this)) {
        qWarning("MppDispBackend: failed to start flip waiter thread");
        goto err_cleanup;
    }

    // Initial present: configure the layer with bufs[0] and commit
    // synchronously (the drm backend's blocking modeset analogue — the
    // screen is up when init() returns). No flip event is waited for
    // here: double buffering starts painting bufs[1], single
    // buffering paints the buffer already shown (same as fb/drm).
    if (!configureLayer(0) || mpp_disp_commit(m_output, 0) < 0) {
        qWarning("MppDispBackend: initial commit failed");
        goto err_cleanup;
    }
    m_backBuf = (m_bufferMode == 1) ? 0 : 1;

    qdisplay_debug("MppDispBackend: up, %dx%d, buffers=%d",
           m_screenSize.width(), m_screenSize.height(), bufferCount(0));
    return true;

err_cleanup:
    cleanup();
    return false;
}

void MppDispBackend::cleanup()
{
    // Bound the flipWait() retry loop before stopping the waiter thread:
    // stop() joins it, and the join ends as soon as the loop comes out of
    // its current eventfd wait and sees m_stopping -- at most one
    // FlipWaiter::kWaitTimeoutMs from here.
    m_stopping.storeRelease(1);
    m_flipWaiter.stop();

    if (m_layer) {
        mpp_disp_layer_destroy(m_layer);
        m_layer = nullptr;
    }
    if (m_output) {
        mpp_disp_output_destroy(m_output);
        m_output = nullptr;
    }
    if (m_dev) {
        // Waits for any in-flight async commit internally. The server
        // releases this client's planes and framebuffers when the
        // client disconnects.
        mpp_disp_device_destroy(m_dev);
        m_dev = nullptr;
    }
    destroyBuffers();
    closeDrm();
}

QSizeF MppDispBackend::screenPhysicalSize(int idx) const
{
    // Assume 100 DPI: mm = pixels * 254 / 1000. A value of 0 causes
    // QFont metrics to overflow.
    Q_UNUSED(idx)
    return QSizeF(m_screenSize.width() * 254 / 1000,
                  m_screenSize.height() * 254 / 1000);
}

void *MppDispBackend::bufferMap(int idx)
{
    Q_UNUSED(idx)
    return m_bufs[m_backBuf].map;
}

uint32_t MppDispBackend::bufferPitch(int idx) const
{
    Q_UNUSED(idx)
    return m_bufs[m_backBuf].pitch;
}

int MppDispBackend::bufferDmaFd(int idx) const
{
    Q_UNUSED(idx)
    return exportFd(m_fd, const_cast<MppDispBuffer *>(&m_bufs[m_backBuf]));
}

void MppDispBackend::swap(int idx)
{
    Q_UNUSED(idx)

    if (m_bufferMode == 1) {
        // Single buffering: the layer keeps showing this one buffer,
        // the engines paint into it in place — no commit needed.
        return;
    }

    // No wait here. The frame is complete (the engines waited for their
    // hardware) and the commit takes effect at VSYNC on its own. What
    // the wait guarantees -- the previous commit has completed, so
    // bufs[m_backBuf] has left scanout and the device's single in-flight
    // slot is free -- is established by waitBackBufferReady() earlier in
    // this frame, and nothing commits in between. Keeping it there takes
    // the wait off the paint that produced the frame.

    // Async commit: the GUI thread never blocks; the completion
    // eventfd is consumed by flipWait() on the FlipWaiter thread.
    if (!configureLayer(m_backBuf))
        return;
    if (mpp_disp_commit_async(m_output, 0, &m_pendingEventFd) < 0) {
        // -EBUSY (previous commit still in flight after the wait
        // timed out) drops this frame; the next one retries.
        qDebug("MppDispBackend: commit_async failed, frame dropped");
        m_pendingEventFd = -1;
        return;
    }
    m_flipWaiter.request();
    m_backBuf = (m_backBuf + 1) % bufferCount(0);
}

void MppDispBackend::waitBackBufferReady(int idx)
{
    Q_UNUSED(idx)

    if (m_bufferMode == 1)
        return;   // single buffer: the layer shows the buffer we paint into

    // The last commit has to have completed: bufs[m_backBuf] must have
    // left scanout, and the device's single in-flight slot must be free
    // for this frame's commit (which happens later, with nothing else
    // committing in between). The blocking wait runs on the FlipWaiter
    // thread; here we only sleep on a condition variable, bounded so a
    // display that stopped signalling cannot hang the UI (same rhythm as
    // the drm backend).
    m_flipWaiter.waitDone();
}

// --- private helpers ---

bool MppDispBackend::openDrm()
{
    uint64_t hasDumbBuf = 0;

    m_fd = ::open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
    if (m_fd == -1) {
        qWarning("MppDispBackend: cannot open /dev/dri/card0: %s", strerror(errno));
        return false;
    }

    if (drmGetCap(m_fd, DRM_CAP_DUMB_BUFFER, &hasDumbBuf) == -1
        || !hasDumbBuf) {
        qWarning("MppDispBackend: dumb buffer not supported");
        ::close(m_fd);
        m_fd = -1;
        return false;
    }
    return true;
}

void MppDispBackend::closeDrm()
{
    if (m_fd != -1) {
        ::close(m_fd);
        m_fd = -1;
    }
}

bool MppDispBackend::probeScreen()
{
    drmModeRes *res;
    drmModeConnector *conn = nullptr;

    res = drmModeGetResources(m_fd);
    if (!res) {
        qWarning("MppDispBackend: failed to get DRM resources");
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
        qWarning("MppDispBackend: no connected connector found");
        drmModeFreeResources(res);
        return false;
    }

    // First mode of the connected connector (same pick as drmbackend).
    m_screenSize = QSize(conn->modes[0].hdisplay, conn->modes[0].vdisplay);

    qdisplay_debug("MppDispBackend: mode=%dx%d", m_screenSize.width(),
           m_screenSize.height());

    drmModeFreeConnector(conn);
    drmModeFreeResources(res);
    return true;
}

bool MppDispBackend::createBuffers()
{
    for (int i = 0; i < bufferCount(0); i++) {
        m_bufs[i] = MppDispBuffer();
        if (!createOneBuffer(&m_bufs[i])) {
            destroyBuffers();
            return false;
        }
    }
    m_backBuf = 0;
    return true;
}

bool MppDispBackend::createOneBuffer(MppDispBuffer *buf)
{
    struct drm_mode_create_dumb creq;
    struct drm_mode_map_dumb mreq;

    memset(&creq, 0, sizeof(creq));
    creq.width = m_screenSize.width();
    creq.height = m_screenSize.height();
    creq.bpp = 32;

    if (drmIoctl(m_fd, DRM_IOCTL_MODE_CREATE_DUMB, &creq) == -1) {
        qWarning("MppDispBackend: failed to create dumb buffer: %s", strerror(errno));
        return false;
    }

    buf->handle = creq.handle;
    buf->pitch = creq.pitch;
    buf->size = creq.size;

    memset(&mreq, 0, sizeof(mreq));
    mreq.handle = buf->handle;
    if (drmIoctl(m_fd, DRM_IOCTL_MODE_MAP_DUMB, &mreq) == -1) {
        qWarning("MppDispBackend: failed to map dumb buffer: %s", strerror(errno));
        goto err_destroy;
    }

    buf->map = mmap(0, buf->size, PROT_READ | PROT_WRITE, MAP_SHARED,
                    m_fd, mreq.offset);
    if (buf->map == MAP_FAILED) {
        qWarning("MppDispBackend: mmap failed: %s", strerror(errno));
        buf->map = nullptr;
        goto err_destroy;
    }

    memset(buf->map, 0, buf->size);
    return true;

err_destroy:
    destroyDumbBuffer(buf->handle);
    buf->handle = 0;
    return false;
}

void MppDispBackend::destroyDumbBuffer(uint32_t handle)
{
    struct drm_mode_destroy_dumb dreq;

    memset(&dreq, 0, sizeof(dreq));
    dreq.handle = handle;
    drmIoctl(m_fd, DRM_IOCTL_MODE_DESTROY_DUMB, &dreq);
}

void MppDispBackend::destroyBuffers()
{
    for (int i = 0; i < bufferCount(0); i++) {
        MppDispBuffer *buf = &m_bufs[i];
        if (buf->map && buf->map != MAP_FAILED)
            munmap(buf->map, buf->size);
        if (buf->dmaFd >= 0) {
            ::close(buf->dmaFd);
            buf->dmaFd = -1;
        }
        if (buf->handle)
            destroyDumbBuffer(buf->handle);
        buf->handle = 0;
        buf->map = nullptr;
    }
}

static int exportFd(int drmFd, MppDispBuffer *buf)
{
    if (buf->dmaFd >= 0 || !buf->handle)
        return buf->dmaFd;

    if (drmPrimeHandleToFD(drmFd, buf->handle, DRM_CLOEXEC, &buf->dmaFd) < 0) {
        qWarning("MppDispBackend: drmPrimeHandleToFD failed: %s", strerror(errno));
        return -1;
    }
    return buf->dmaFd;
}

bool MppDispBackend::configureLayer(int bufIdx)
{
    struct mpp_buf mppBuf;
    struct mpp_disp_layer_config cfg;
    MppDispBuffer *buf = &m_bufs[bufIdx];

    // The fd must stay alive while the commit is in flight: it is
    // sent to the server with SCM_RIGHTS on every commit.
    if (exportFd(m_fd, buf) < 0)
        return false;

    memset(&mppBuf, 0, sizeof(mppBuf));
    mppBuf.buf_type = MPP_DMA_BUF_FD;
    mppBuf.fd[0] = buf->dmaFd;
    mppBuf.stride[0] = buf->pitch;
    mppBuf.size.width = m_screenSize.width();
    mppBuf.size.height = m_screenSize.height();
    mppBuf.format = MPP_FMT_ARGB_8888;

    memset(&cfg, 0, sizeof(cfg));
    cfg.buf = &mppBuf;
    cfg.dst = (struct mpp_rect){ 0, 0, m_screenSize.width(),
                                 m_screenSize.height() };
    cfg.src = cfg.dst;
    cfg.zpos = m_zpos;
    // Straight ARGB32 (see screenFormat()): the DE has to apply the
    // alpha multiply itself. Leaving blend_mode at 0 would declare the
    // buffer premultiplied and leave semi-transparent pixels too bright.
    cfg.blend_mode = MPP_DISP_BLEND_COVERAGE;
    cfg.alpha.enable = 1;
    cfg.alpha.mode = 0;      // 0 = pixel alpha
    cfg.alpha.value = 255;

    // configure() writes the layer's pending state; the buffer is
    // imported by the commit (DIRECT) or by the server (IPC).
    if (mpp_disp_layer_configure(m_layer, &cfg) < 0) {
        qWarning("MppDispBackend: mpp_disp_layer_configure failed");
        return false;
    }
    return true;
}

void MppDispBackend::flipWait(void *arg)
{
    MppDispBackend *self = static_cast<MppDispBackend *>(arg);
    int ret;

    // mpp_disp_eventfd_wait() gives up on timeout without releasing the
    // device's in-flight slot, so retry until the server signals the
    // eventfd. The timeout is only a service interval: an eventfd is a
    // counter, so a present that arrives between two calls is not lost,
    // and in normal operation the event is there well within one vblank.
    // Its one real effect is how long cleanup()'s join can take, because
    // the loop cannot see m_stopping while it is blocked in here.
    while (!self->m_stopping.loadAcquire()) {
        ret = mpp_disp_eventfd_wait(self->m_dev, self->m_pendingEventFd,
                                   FlipWaiter::kWaitTimeoutMs);
        if (ret != -ETIMEDOUT)
            break;
    }
}
