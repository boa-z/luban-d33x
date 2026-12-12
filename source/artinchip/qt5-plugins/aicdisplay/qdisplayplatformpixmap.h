/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef QDISPLAYPLATFORMPIXMAP_H
#define QDISPLAYPLATFORMPIXMAP_H

#include <qpa/qplatformpixmap.h>
#include <QImage>

class QDisplayPlatformPixmap : public QPlatformPixmap
{
public:
    explicit QDisplayPlatformPixmap(PixelType type);
    ~QDisplayPlatformPixmap() override;

    QPlatformPixmap *createCompatiblePlatformPixmap() const override;

    void resize(int width, int height) override;
    void fromImage(const QImage &image,
                   Qt::ImageConversionFlags flags) override;
    void copy(const QPlatformPixmap *data, const QRect &rect) override;
    void fill(const QColor &color) override;
    bool hasAlphaChannel() const override;
    QImage toImage() const override;
    QImage toImage(const QRect &rect) const override;
    QPaintEngine *paintEngine() const override;

    int metric(QPaintDevice::PaintDeviceMetric metric) const override;
    qreal devicePixelRatio() const override { return 1.0; }
    void setDevicePixelRatio(qreal) override {}

    // DMA-BUF access for Ge2dPaintEngine zero-copy blit
    int dmaBufFd() const { return m_dmaFd; }
    int dmaStride() const { return m_dmaStride; }
    bool hasDmaBuf() const { return m_dmaFd >= 0; }
    QSize dmaSize() const { return m_dmaSize; }
    QImage::Format dmaFormat() const { return m_dmaFormat; }

    static const int QDisplayPixmapClass = CustomClass + 1;

private:
    QImage m_image;
    int m_dmaFd = -1;
    uchar *m_dmaData = nullptr;
    int m_dmaDataSize = 0;
    int m_dmaStride = 0;
    QSize m_dmaSize;
    QImage::Format m_dmaFormat = QImage::Format_Invalid;
};

#endif // QDISPLAYPLATFORMPIXMAP_H
