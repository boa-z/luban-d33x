/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#include "qdisplayscreen.h"
#include "qdisplaydebug.h"
#include "qdisplay_util.h"
#include <QtGui/qpa/qwindowsysteminterface.h>

QDisplayScreen::QDisplayScreen(DisplayBackend *backend, int idx,
                               int rotationDegrees)
    : m_backend(backend)
    , m_idx(idx)
    , m_rotationDegrees(rotationDegrees)
{
    m_depth = backend->screenDepth(idx);
    m_format = backend->screenFormat(idx);
    applyRotation();

    qdisplay_debug("QDisplayScreen: %dx%d, depth=%d, rotation=%d",
                   m_backend->screenSize(m_idx).width(),
                   m_backend->screenSize(m_idx).height(),
                   m_depth, m_rotationDegrees);
}

QDisplayScreen::~QDisplayScreen()
{
}

void QDisplayScreen::applyRotation()
{
    const QSize phys = m_backend->screenSize(m_idx);
    const bool swap = ((m_rotationDegrees / 90) & 1) != 0;

    // Qt geometry: the physical panel size rotated by the content
    // rotation (width and height exchanged at 90/270).
    m_geometry = QRect(QPoint(0, 0),
                       swap ? QSize(phys.height(), phys.width()) : phys);

    // Physical size in mm follows the geometry so the DPI stays
    // consistent on both axes after a 90/270 rotation.
    QSize mm = m_backend->screenPhysicalSize(m_idx).toSize();
    m_physicalSize = swap ? QSize(mm.height(), mm.width()) : mm;
}

Qt::ScreenOrientation QDisplayScreen::orientation() const
{
    const QSize phys = m_backend->screenSize(m_idx);
    return qdisplay_orientation(m_rotationDegrees,
                                phys.width() >= phys.height());
}

Qt::ScreenOrientation QDisplayScreen::nativeOrientation() const
{
    const QSize phys = m_backend->screenSize(m_idx);
    return qdisplay_orientation(0, phys.width() >= phys.height());
}

void QDisplayScreen::setRotation(int degrees)
{
    if (degrees != 0 && degrees != 90 && degrees != 180 && degrees != 270) {
        qWarning("QDisplayScreen: invalid rotation %d", degrees);
        return;
    }
    if (degrees == m_rotationDegrees)
        return;
    m_rotationDegrees = degrees;
    ++m_rotationGeneration;
    applyRotation();
}

void *QDisplayScreen::currentBuffer() const
{
    return m_backend->bufferMap(m_idx);
}

int QDisplayScreen::currentDmaFd() const
{
    return m_backend->bufferDmaFd(m_idx);
}

uint32_t QDisplayScreen::currentPhyAddr() const
{
    return m_backend->bufferPhyAddr(m_idx);
}

uint32_t QDisplayScreen::currentPitch() const
{
    return m_backend->bufferPitch(m_idx);
}

QSize QDisplayScreen::bufferSize() const
{
    return m_backend->bufferSize(m_idx);
}

int QDisplayScreen::bufferCount() const
{
    return m_backend->bufferCount(m_idx);
}

void QDisplayScreen::setFramePresentedCallback(
        std::function<void(int)> callback)
{
    m_framePresented = callback;
}

void QDisplayScreen::swapBuffers()
{
    m_backend->swap(m_idx);
    // The frame that reaches here was painted for the current generation:
    // QDisplayBackingStore::flush() drops stale frames before presenting.
    if (m_framePresented)
        m_framePresented(m_rotationGeneration);
}

void QDisplayScreen::waitBackBufferReady()
{
    m_backend->waitBackBufferReady(m_idx);
}

void QDisplayScreen::waitPresentComplete()
{
    m_backend->waitPresentComplete(m_idx);
}
