/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#include "fbbackend.h"
#include "qdisplaydebug.h"

#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <errno.h>
#include <string.h>

FbBackend::FbBackend()
    : m_fd(-1)
    , m_map(nullptr)
    , m_mapSize(0)
    , m_doubleBuffer(false)
    , m_backBuf(0)
    , m_vsyncSupported(false)
{
    memset(&m_var, 0, sizeof(m_var));
    memset(&m_fix, 0, sizeof(m_fix));
}

FbBackend::~FbBackend()
{
    cleanup();
}

bool FbBackend::init()
{
    m_fd = ::open("/dev/fb0", O_RDWR);
    if (m_fd == -1) {
        qWarning("FbBackend: Cannot open /dev/fb0: %s", strerror(errno));
        return false;
    }

    if (ioctl(m_fd, FBIOGET_VSCREENINFO, &m_var) == -1) {
        qWarning("FbBackend: FBIOGET_VSCREENINFO failed: %s", strerror(errno));
        ::close(m_fd);
        m_fd = -1;
        return false;
    }

    if (ioctl(m_fd, FBIOGET_FSCREENINFO, &m_fix) == -1) {
        qWarning("FbBackend: FBIOGET_FSCREENINFO failed: %s", strerror(errno));
        ::close(m_fd);
        m_fd = -1;
        return false;
    }

    m_mapSize = m_fix.smem_len;
    m_map = static_cast<uchar *>(mmap(nullptr, m_mapSize, PROT_READ | PROT_WRITE,
                                      MAP_SHARED, m_fd, 0));
    if (m_map == MAP_FAILED) {
        qWarning("FbBackend: mmap failed: %s", strerror(errno));
        m_map = nullptr;
        ::close(m_fd);
        m_fd = -1;
        return false;
    }

    // Auto-detect double buffering: the driver must have allocated at
    // least two frames worth of video memory.
    m_doubleBuffer = (m_var.yres_virtual >= 2 * m_var.yres)
                  && (m_fix.smem_len >= (size_t)m_fix.line_length * 2 * m_var.yres);

    QByteArray env = qgetenv("QT5_QDISPLAY_BUFFER_MODE");
    if (env == "1") {
        m_doubleBuffer = false;
    } else if (env == "0" && !m_doubleBuffer) {
        qWarning("FbBackend: double buffering forced but not supported "
                 "by the driver (yres_virtual=%d, smem_len=%u)",
                 m_var.yres_virtual, m_fix.smem_len);
    }

    if (m_doubleBuffer) {
        // Start painting on the back buffer (1). Buffer 0 is the front
        // buffer: it shows the boot console/logo and is being scanned
        // until the first pan, so painting there would race the scanout
        // (first-frame tearing) and start from stale boot content.
        m_backBuf = 1;
        // Buffer 1 has never been written; clear it so the areas the
        // first frame does not cover start from black instead of
        // uninitialized memory.
        memset(m_map + frameOffset(m_backBuf), 0,
               (size_t)m_fix.line_length * m_var.yres);
    } else {
        m_backBuf = 0;
    }

    if (m_doubleBuffer && qgetenv("QT5_QDISPLAY_VSYNC") != "0")
        startVsyncThread();

    qdisplay_debug("FbBackend: %dx%d bpp=%d line_length=%d smem=%p phy=0x%08x "
                   "double_buffer=%d",
                   m_var.xres, m_var.yres, m_var.bits_per_pixel,
                   m_fix.line_length, m_map, m_fix.smem_start, m_doubleBuffer);
    return true;
}

void FbBackend::cleanup()
{
    // Stop the vsync thread before closing the fd it may be polling on.
    m_flipWaiter.stop();

    if (m_map) {
        munmap(m_map, m_mapSize);
        m_map = nullptr;
        m_mapSize = 0;
    }
    if (m_fd != -1) {
        ::close(m_fd);
        m_fd = -1;
    }
}

QSize FbBackend::screenSize(int idx) const
{
    Q_UNUSED(idx)
    return QSize(m_var.xres, m_var.yres);
}

QImage::Format FbBackend::screenFormat(int idx) const
{
    Q_UNUSED(idx)
    // The pixel layout is described by the red/green/blue/transp
    // fb_bitfield entries of fb_var_screeninfo: the offsets give the
    // channel order, green.length distinguishes 565 from 555.
    if (m_var.red.offset == 16 && m_var.green.offset == 8
        && m_var.blue.offset == 0) {
        // Standard little-endian RGB order
        if (m_var.transp.length == 8 && m_var.transp.offset == 24)
            return QImage::Format_ARGB32;
        return QImage::Format_RGB32;          // XRGB8888
    }
    if (m_var.bits_per_pixel == 24
        && m_var.red.offset == 16 && m_var.blue.offset == 0)
        return QImage::Format_RGB888;
    if (m_var.bits_per_pixel == 16) {
        if (m_var.green.length == 6)
            return QImage::Format_RGB16;      // RGB565
        if (m_var.green.length == 5)
            return QImage::Format_RGB555;     // RGB555
    }
    // BGR layouts (red.offset==0) have no matching QImage format in
    // Qt 5.7; a conversion path would be needed if such a driver shows up.
    qWarning("FbBackend: unsupported pixel layout "
             "bpp=%d r(%d,%d) g(%d,%d) b(%d,%d) t(%d,%d), falling back to RGB32",
             m_var.bits_per_pixel,
             m_var.red.offset, m_var.red.length,
             m_var.green.offset, m_var.green.length,
             m_var.blue.offset, m_var.blue.length,
             m_var.transp.offset, m_var.transp.length);
    return QImage::Format_RGB32;
}

int FbBackend::screenDepth(int idx) const
{
    Q_UNUSED(idx)
    return m_var.bits_per_pixel;
}

QSizeF FbBackend::screenPhysicalSize(int idx) const
{
    Q_UNUSED(idx)
    // var.width/height are the physical dimensions in millimeters, but
    // drivers often leave them zero. Qt 5.7's QPlatformScreen::
    // logicalDpi() divides by this value without checking: zero yields
    // +inf DPI, and the font engine then derives a garbage pixel size
    // (QFontEngineBox floods "setPixel out of range" warnings).
    // Fall back to a 100 DPI assumption like the DRM backend.
    if (m_var.width > 0 && m_var.height > 0)
        return QSizeF(m_var.width, m_var.height);
    return QSizeF(m_var.xres * 254 / 1000, m_var.yres * 254 / 1000);
}

int FbBackend::frameOffset(int frameIdx) const
{
    return frameIdx * m_fix.line_length * m_var.yres;
}

void *FbBackend::bufferMap(int idx)
{
    Q_UNUSED(idx)
    return m_map + frameOffset(m_backBuf);
}

uint32_t FbBackend::bufferPitch(int idx) const
{
    Q_UNUSED(idx)
    return m_fix.line_length;
}

QSize FbBackend::bufferSize(int idx) const
{
    Q_UNUSED(idx)
    return QSize(m_var.xres, m_var.yres);
}

uint32_t FbBackend::bufferPhyAddr(int idx) const
{
    Q_UNUSED(idx)
    return m_fix.smem_start + frameOffset(m_backBuf);
}

int FbBackend::bufferCount(int idx) const
{
    Q_UNUSED(idx)
    return m_doubleBuffer ? 2 : 1;
}

void FbBackend::swap(int idx)
{
    Q_UNUSED(idx)
    if (!m_doubleBuffer)
        return;    // single buffering: painted directly, nothing to present

    // The current m_backBuf holds the frame painted during this cycle
    // (bufferMap() returned its address). Present it first, then switch
    // to the other buffer for the next paint cycle.
    //
    // No wait here: the pan takes effect at the next vblank on its own,
    // and the buffer it replaces stays on screen until then. The wait
    // belongs where that buffer is written again -- see
    // waitBackBufferReady().
    m_var.yoffset = m_backBuf * m_var.yres;
    if (ioctl(m_fd, FBIOPAN_DISPLAY, &m_var) == -1) {
        // Pan failed: keep m_backBuf, the next paint cycle repaints the
        // same buffer and swap will retry presenting it.
        qWarning("FbBackend: FBIOPAN_DISPLAY failed: %s", strerror(errno));
        return;
    }
    m_backBuf ^= 1;

    if (m_vsyncSupported)
        m_flipWaiter.request();
}

void FbBackend::waitBackBufferReady(int idx)
{
    Q_UNUSED(idx)

    if (!m_doubleBuffer || !m_vsyncSupported)
        return;   // nothing is scanned out of the buffer we paint into

    // The buffer about to be written stopped being displayed when the
    // previous pan took effect at vblank. The blocking wait runs on the
    // vsync thread (FlipWaiter); here we only sleep on a condition
    // variable, bounded so a display that stopped signalling cannot hang
    // the UI (see FlipWaiter::kWaitTimeoutMs).
    m_flipWaiter.waitDone();
}

void FbBackend::waitPresentComplete(int idx)
{
    Q_UNUSED(idx)

    // Single buffering has no flip to wait for, and the vsync thread is
    // not started in that mode: FlipWaiter's mutex/cond are never
    // initialized, so waitDone() must not touch them.
    if (!m_doubleBuffer || !m_vsyncSupported)
        return;

    m_flipWaiter.waitDone();
}

void FbBackend::startVsyncThread()
{
    unsigned int zero = 0;

    // Probe once: standard FBIO_WAITFORVSYNC (fb.h). Drivers without
    // vsync support answer -EINVAL immediately; the AIC display engine
    // (aic_fb.c) blocks until the next vblank (one frame period, set by
    // the pixel clock). The probe result is final, so no locking is
    // needed on the m_vsyncSupported reads afterwards.
    if (ioctl(m_fd, FBIO_WAITFORVSYNC, &zero) == -1) {
        qdisplay_debug("FbBackend: FBIO_WAITFORVSYNC unsupported (%s), "
                       "vsync sync disabled", strerror(errno));
        return;
    }

    if (!m_flipWaiter.start(vsyncWait, this)) {
        qWarning("FbBackend: failed to create vsync thread");
        return;
    }
    m_vsyncSupported = true;
    qdisplay_debug("FbBackend: vsync thread started");
}

void FbBackend::vsyncWait(void *arg)
{
    FbBackend *self = static_cast<FbBackend *>(arg);
    unsigned int zero = 0;

    // Block until the pan submitted by the renderer takes effect at
    // vblank (one frame period, set by the pixel clock). Errors here
    // are transient and the renderer's own bounded wait handles them.
    ioctl(self->m_fd, FBIO_WAITFORVSYNC, &zero);
}
