/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef FBBACKEND_H
#define FBBACKEND_H

#include <QSize>
#include <linux/fb.h>
#include "../displaybackend.h"
#include "../flipwaiter.h"

/*
 * fbdev display backend: /dev/fb0 with a mmapped framebuffer.
 *
 * Buffering is auto-detected at init(): double buffering is used when
 * the driver allocates at least two frames (yres_virtual >= 2*yres and
 * smem_len covers both), switching frames via FBIOPAN_DISPLAY. Otherwise
 * rendering writes directly into the single visible framebuffer.
 * QT5_QDISPLAY_BUFFER_MODE overrides the detection (1=single, 0=double).
 *
 * GE2D blits target the framebuffer's physical address
 * (fix.smem_start + frame offset).
 */
class FbBackend : public DisplayBackend
{
public:
    FbBackend();
    ~FbBackend();

    // DisplayBackend interface
    bool init() override;
    void cleanup() override;
    int screenCount() const override { return 1; }
    QSize screenSize(int idx) const override;
    QImage::Format screenFormat(int idx) const override;
    int screenDepth(int idx) const override;
    QSizeF screenPhysicalSize(int idx) const override;
    void *bufferMap(int idx) override;
    uint32_t bufferPitch(int idx) const override;
    QSize bufferSize(int idx) const override;
    int bufferDmaFd(int idx) const override { Q_UNUSED(idx) return -1; }
    uint32_t bufferPhyAddr(int idx) const override;
    int bufferCount(int idx) const override;
    void swap(int idx) override;
    void waitBackBufferReady(int idx) override;
    void waitPresentComplete(int idx) override;

private:
    // Byte offset of frame |frameIdx| inside the mapped framebuffer
    int frameOffset(int frameIdx) const;

    // Vsync-synchronized panning (double buffer only)
    void startVsyncThread();
    static void vsyncWait(void *arg);

    int m_fd;
    struct fb_var_screeninfo m_var;
    struct fb_fix_screeninfo m_fix;
    uchar *m_map;
    size_t m_mapSize;
    bool m_doubleBuffer;
    int m_backBuf;

    // Set once by the init() probe, read-only afterwards
    bool m_vsyncSupported;
    FlipWaiter m_flipWaiter;
};

#endif // FBBACKEND_H
