/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef MPP_DISP_BACKEND_H
#define MPP_DISP_BACKEND_H

#include <QSize>
#include <QImage>
#include <QAtomicInt>

#include "../displaybackend.h"
#include "../flipwaiter.h"

/*
 * mpp_disp display backend: presents through the mpp_disp library of
 * aic-mpp (libmpp_disp) instead of owning the DRM device.
 * mpp_disp_device_create() auto-selects the mode: when mpp_disp_server
 * is running (S00display, socket present) this backend is an IPC client
 * and the server owns the DRM master, planes and atomic commits;
 * otherwise it falls back to in-process (DIRECT) commits. Unlike the
 * drm backend this one keeps no planes/CRTC state of its own: each
 * frame the back buffer is handed to a single mpp_disp layer and
 * presented with one async commit.
 *
 * The screen buffers are still allocated by this backend (dumb GEM,
 * mmap-able for the CPU path and prime-able for the engines and for
 * the mpp_disp layer import), so only a read-only DRM fd is needed — no
 * DRM master. Connector/mode probing is duplicated from drmbackend on
 * purpose: the two backends evolve independently (see commit msg).
 *
 * Frame sync mirrors drmbackend: swap() submits the next async commit,
 * and waitBackBufferReady() -- called before the next frame is written
 * into the buffer -- waits for the previous commit's eventfd on the
 * FlipWaiter thread. mpp_disp allows at most one async commit in flight
 * per device, which matches this single-pending design: the wait also
 * guarantees that in-flight slot is free again.
 */

struct MppDispBuffer {
    MppDispBuffer() : handle(0), pitch(0), size(0), map(nullptr), dmaFd(-1) {}
    uint32_t handle;
    uint32_t pitch;
    uint64_t size;
    void *map;
    int dmaFd;   // cached dmabuf fd, exported lazily by bufferDmaFd()
};

struct mpp_disp_device;
struct mpp_disp_output;
struct mpp_disp_layer;

class MppDispBackend : public DisplayBackend
{
public:
    MppDispBackend();
    ~MppDispBackend();

    MppDispBackend(const MppDispBackend &) = delete;
    MppDispBackend &operator=(const MppDispBackend &) = delete;

    // DisplayBackend interface
    bool init() override;
    void cleanup() override;
    int screenCount() const override { return 1; }
    QSize screenSize(int idx) const override { Q_UNUSED(idx) return m_screenSize; }
    // ARGB rather than XRGB: the layer is meant to be composited with the
    // other layers. Straight, not premultiplied, matching what its two
    // writers produce (the ArtVG blend output by default, Qt's
    // non-premultiplied store path).
    QImage::Format screenFormat(int idx) const override
    {
        Q_UNUSED(idx)
        return QImage::Format_ARGB32;
    }
    int screenDepth(int idx) const override { Q_UNUSED(idx) return 32; }
    QSizeF screenPhysicalSize(int idx) const override;
    void *bufferMap(int idx) override;
    uint32_t bufferPitch(int idx) const override;
    QSize bufferSize(int idx) const override { Q_UNUSED(idx) return m_screenSize; }
    int bufferDmaFd(int idx) const override;
    uint32_t bufferPhyAddr(int idx) const override { Q_UNUSED(idx) return 0; }
    int bufferCount(int idx) const override
    { Q_UNUSED(idx) return m_bufferMode == 1 ? 1 : 2; }
    void swap(int idx) override;
    void waitBackBufferReady(int idx) override;

private:
    bool openDrm();
    void closeDrm();
    bool probeScreen();
    bool createBuffers();
    void destroyBuffers();
    bool createOneBuffer(MppDispBuffer *buf);
    void destroyDumbBuffer(uint32_t handle);
    bool configureLayer(int bufIdx);

    // FlipWaiter callback: block until the pending async commit's
    // eventfd signals. mpp_disp_eventfd_wait() times out (500ms)
    // without releasing the in-flight slot, so retry until it signals;
    // cleanup() sets m_stopping to bound the retry loop.
    static void flipWait(void *arg);

    int m_fd;
    int m_bufferMode;
    int m_zpos;
    QSize m_screenSize;
    MppDispBuffer m_bufs[2];
    int m_backBuf;

    struct mpp_disp_device *m_dev;
    struct mpp_disp_output *m_output;
    struct mpp_disp_layer *m_layer;

    // eventfd of the in-flight async commit. Written by the renderer
    // in swap() before FlipWaiter::request(); read by flipWait() on
    // the waiter thread only after request() has armed it, and never
    // written again before the waiter finished, so no atomic needed.
    int m_pendingEventFd;
    QAtomicInt m_stopping;

    FlipWaiter m_flipWaiter;
};

#endif // MPP_DISP_BACKEND_H
