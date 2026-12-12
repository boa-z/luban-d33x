/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef AICPAINTDEVICE_H
#define AICPAINTDEVICE_H

#include <QPaintDevice>

class QPaintEngine;

// QPaintDevice forwarding metrics to the compiled-in hardware paint
// engine. Shared by the ArtVG and GE2D engines (no engine-specific
// dependency beyond the QPaintEngine interface).
class AicPaintDevice : public QPaintDevice
{
public:
    AicPaintDevice(QPaintEngine *engine, int width, int height,
                   int depth, int dpm);
    ~AicPaintDevice() override;

    QPaintEngine *paintEngine() const override;

    void setMetrics(int width, int height, int depth);

protected:
    int metric(PaintDeviceMetric m) const override;

private:
    QPaintEngine *m_engine;
    int m_width;
    int m_height;
    int m_depth;
    int m_dpm;
};

#endif // AICPAINTDEVICE_H
