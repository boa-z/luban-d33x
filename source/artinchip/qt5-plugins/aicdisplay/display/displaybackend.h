/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef DISPLAYBACKEND_H
#define DISPLAYBACKEND_H

#include <QSize>
#include <QSizeF>
#include <QImage>
#include <stdint.h>

/*
 * Display backend abstraction: DRM (KMS) and fbdev share the same QPA
 * glue (screen/window/backingstore), only the "how to show a buffer"
 * part differs. Exactly one backend is compiled in, selected at build
 * time via the AIC_DISPLAY_BACKEND qmake variable (drm | mpp_disp | fb).
 */
class DisplayBackend
{
public:
    virtual ~DisplayBackend() {}

    // Open device, set display mode, allocate frame buffers
    virtual bool init() = 0;
    virtual void cleanup() = 0;

    virtual int screenCount() const = 0;

    // --- Static screen info (used to construct QPlatformScreen) ---
    virtual QSize         screenSize(int idx) const = 0;
    virtual QImage::Format screenFormat(int idx) const = 0;
    virtual int           screenDepth(int idx) const = 0;
    virtual QSizeF        screenPhysicalSize(int idx) const = 0;

    // --- Current back buffer access (rendering target) ---
    // CPU-mapped address for direct pixel writes (memcpy fallback)
    virtual void     *bufferMap(int idx) = 0;
    virtual uint32_t  bufferPitch(int idx) const = 0;
    virtual QSize     bufferSize(int idx) const = 0;

    // GE2D blit target:
    //   DRM:   bufferDmaFd() is a cached dmabuf fd, bufferPhyAddr() = 0
    //   fbdev: bufferPhyAddr() = fix.smem_start, bufferDmaFd() = -1
    virtual int      bufferDmaFd(int idx) const = 0;
    virtual uint32_t bufferPhyAddr(int idx) const = 0;

    // 1 = single buffering (paint directly, swap is a no-op),
    // 2 = double buffering (paint back buffer, swap presents it)
    virtual int bufferCount(int idx) const = 0;

    // Present the current back buffer to the display. Must not block on
    // the previous presentation: it takes effect at the next vblank on
    // its own, and nothing is written to that buffer before then.
    virtual void swap(int idx) = 0;

    // Wait until the current back buffer is free to be written again. It
    // was on screen until the previous swap took effect at vblank, so
    // callers wait here -- before the frame is copied into it -- rather
    // than in swap(), which would block the paint that could have run
    // meanwhile. Returns immediately when there is no flip to wait for
    // (single buffering).
    virtual void waitBackBufferReady(int idx) = 0;

    // Wait until the buffer presented by the last swap() is actually on
    // screen. Single buffering may be a no-op.
    virtual void waitPresentComplete(int idx) { (void)idx; }
};

// Returns the backend selected at build time (AIC_DISPLAY_BACKEND).
DisplayBackend *createDisplayBackend();

#endif // DISPLAYBACKEND_H
