/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#include "aicpaintdevice.h"
#include <QPaintEngine>

AicPaintDevice::AicPaintDevice(QPaintEngine *engine, int width,
                               int height, int depth, int dpm)
    : m_engine(engine)
    , m_width(width)
    , m_height(height)
    , m_depth(depth)
    , m_dpm(dpm)
{
}

AicPaintDevice::~AicPaintDevice()
{
}

QPaintEngine *AicPaintDevice::paintEngine() const
{
    return m_engine;
}

void AicPaintDevice::setMetrics(int width, int height, int depth)
{
    m_width = width;
    m_height = height;
    m_depth = depth;
}

int AicPaintDevice::metric(PaintDeviceMetric m) const
{
    switch (m) {
    case PdmWidth:
        return m_width;
    case PdmHeight:
        return m_height;
    case PdmWidthMM:
        return m_dpm > 0 ? (static_cast<qint64>(m_width) * 1000) / m_dpm : 0;
    case PdmHeightMM:
        return m_dpm > 0 ? (static_cast<qint64>(m_height) * 1000) / m_dpm : 0;
    case PdmNumColors:
        return 0;
    case PdmDepth:
        return m_depth;
    case PdmDpiX:
        return qRound(m_dpm * 0.0254);
    case PdmDpiY:
        return qRound(m_dpm * 0.0254);
    case PdmPhysicalDpiX:
        return qRound(m_dpm * 0.0254);
    case PdmPhysicalDpiY:
        return qRound(m_dpm * 0.0254);
    case PdmDevicePixelRatio:
        return 1;
    default:
        return QPaintDevice::metric(m);
    }
}
