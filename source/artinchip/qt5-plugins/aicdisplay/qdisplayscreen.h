/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef QDISPLAYSCREEN_H
#define QDISPLAYSCREEN_H

#include <qpa/qplatformscreen.h>
#include <QImage>
#include "display/displaybackend.h"
#include <functional>


class QDisplayScreen : public QPlatformScreen
{
public:
    explicit QDisplayScreen(DisplayBackend *backend, int idx,
                            int rotationDegrees);
    ~QDisplayScreen();

    QRect geometry() const override { return m_geometry; }
    int depth() const override { return m_depth; }
    QImage::Format format() const override { return m_format; }
    QSizeF physicalSize() const override { return QSizeF(m_physicalSize); }
    Qt::ScreenOrientation orientation() const override;
    Qt::ScreenOrientation nativeOrientation() const override;

    QPlatformCursor *cursor() const override { return nullptr; }

    // Content rotation in degrees (0/90/180/270, clockwise). The Qt
    // geometry reported above is this rotation applied to the physical
    // panel size; the back buffer accessors below stay physical, the
    // engines rotate while blitting into them.
    int rotationDegrees() const { return m_rotationDegrees; }
    // Recomputes geometry/physicalSize/orientation. The caller
    // (integration) broadcasts the change to Qt afterwards.
    void setRotation(int degrees);

    // Access to the current back buffer (forwarded to the backend)
    void *currentBuffer() const;
    int currentDmaFd() const;
    uint32_t currentPhyAddr() const;
    uint32_t currentPitch() const;
    QSize bufferSize() const;
    int bufferCount() const;
    void swapBuffers();
    // Call before writing the current back buffer: it was on screen until
    // the previous swap took effect at vblank.
    void waitBackBufferReady();
    void waitPresentComplete();
    int rotationGeneration() const { return m_rotationGeneration; }
    void setFramePresentedCallback(std::function<void(int)> callback);

private:
    void applyRotation();

    DisplayBackend *m_backend;
    int m_idx;
    int m_rotationDegrees;
    QRect m_geometry;
    int m_depth;
    QImage::Format m_format;
    QSize m_physicalSize;

    std::function<void(int)> m_framePresented;
    int m_rotationGeneration = 0;
};

#endif // QDISPLAYSCREEN_H
