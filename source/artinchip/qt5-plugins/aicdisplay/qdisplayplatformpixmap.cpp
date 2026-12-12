/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#include "qdisplayplatformpixmap.h"
#include "qdisplaydebug.h"

#include <QImageReader>
#include <QPainter>
#include <unistd.h>
#include <dma_allocator.h>

QDisplayPlatformPixmap::QDisplayPlatformPixmap(PixelType type)
    : QPlatformPixmap(type, QDisplayPixmapClass)
    , m_dmaFd(-1)
    , m_dmaData(nullptr)
    , m_dmaDataSize(0)
    , m_dmaStride(0)
    , m_dmaFormat(QImage::Format_Invalid)
{
}

QDisplayPlatformPixmap::~QDisplayPlatformPixmap()
{
    if (m_dmaFd >= 0)
        dmabuf_munmap(m_dmaData, m_dmaDataSize);
    if (m_dmaFd >= 0)
        close(m_dmaFd);
}

QPlatformPixmap *QDisplayPlatformPixmap::createCompatiblePlatformPixmap() const
{
    return new QDisplayPlatformPixmap(pixelType());
}

void QDisplayPlatformPixmap::resize(int width, int height)
{
    if (m_dmaFd >= 0) {
        dmabuf_munmap(m_dmaData, m_dmaDataSize);
        close(m_dmaFd);
        m_dmaFd = -1;
        m_dmaData = nullptr;
        m_dmaDataSize = 0;
        m_dmaStride = 0;
        m_dmaSize = QSize();
        m_dmaFormat = QImage::Format_Invalid;
    }
    m_image = QImage(width, height, QImage::Format_ARGB32_Premultiplied);
    w = width;
    h = height;
    d = m_image.depth();
    is_null = false;
}

void QDisplayPlatformPixmap::fromImage(const QImage &image,
                                      Qt::ImageConversionFlags flags)
{
    Q_UNUSED(flags)

    // Release previous DMA-BUF
    if (m_dmaFd >= 0) {
        dmabuf_munmap(m_dmaData, m_dmaDataSize);
        close(m_dmaFd);
        m_dmaFd = -1;
        m_dmaData = nullptr;
        m_dmaDataSize = 0;
        m_dmaStride = 0;
        m_dmaSize = QSize();
        m_dmaFormat = QImage::Format_Invalid;
    }

    // Check for DMA-BUF metadata from aicimage decode (single-fd ARGB32)
    bool ok = false;
    int srcFd = image.text(QStringLiteral("AicDmaBuf")).toInt(&ok);
    if (ok && srcFd >= 0) {
        quintptr origAddr =
            image.text(QStringLiteral("AicDmaBufAddr")).toULongLong(&ok);
        if (ok && origAddr == reinterpret_cast<quintptr>(image.constBits())) {
            m_dmaFd = dup(srcFd);
            if (m_dmaFd >= 0) {
                m_dmaSize = image.size();
                m_dmaStride = image.bytesPerLine();
                m_dmaFormat = image.format();
                m_dmaDataSize = m_dmaStride * m_dmaSize.height();
                m_dmaData = dmabuf_mmap(m_dmaFd, m_dmaDataSize);
                if (m_dmaData) {
                    m_image = QImage(m_dmaData, m_dmaSize.width(),
                                     m_dmaSize.height(), m_dmaStride,
                                     m_dmaFormat);
                    w = m_dmaSize.width();
                    h = m_dmaSize.height();
                    d = m_image.depth();
                    is_null = false;
                    qdisplay_debug("QDisplayPlatformPixmap: DMA-BUF %dx%d fd=%d stride=%d",
                                 w, h, m_dmaFd, m_dmaStride);
                    return;
                }
                close(m_dmaFd);
                m_dmaFd = -1;
            }
        }
    }

    // Fallback: raster copy
    m_image = image.convertToFormat(QImage::Format_ARGB32);
    w = m_image.width();
    h = m_image.height();
    d = m_image.depth();
    is_null = m_image.isNull();
}

void QDisplayPlatformPixmap::copy(const QPlatformPixmap *data,
                                  const QRect &rect)
{
    if (!data || data->classId() != QDisplayPixmapClass) {
        qWarning("QDisplayPlatformPixmap::copy: unexpected pixmap type");
        return;
    }
    const QDisplayPlatformPixmap *src =
        static_cast<const QDisplayPlatformPixmap *>(data);
    QPainter p(&m_image);
    p.drawImage(rect.topLeft(), src->m_image, rect);
    p.end();
}

void QDisplayPlatformPixmap::fill(const QColor &color)
{
    m_image.fill(color);
}

bool QDisplayPlatformPixmap::hasAlphaChannel() const
{
    return m_image.hasAlphaChannel();
}

QImage QDisplayPlatformPixmap::toImage() const
{
    return m_image;
}

QImage QDisplayPlatformPixmap::toImage(const QRect &rect) const
{
    return m_image.copy(rect);
}

QPaintEngine *QDisplayPlatformPixmap::paintEngine() const
{
    return m_image.paintEngine();
}

int QDisplayPlatformPixmap::metric(
    QPaintDevice::PaintDeviceMetric metric) const
{
    switch (metric) {
    case QPaintDevice::PdmWidth:
        return m_image.width();
    case QPaintDevice::PdmHeight:
        return m_image.height();
    case QPaintDevice::PdmWidthMM:
        return qRound(m_image.width() * 25.4 / 100);
    case QPaintDevice::PdmHeightMM:
        return qRound(m_image.height() * 25.4 / 100);
    case QPaintDevice::PdmNumColors:
        return 0;
    case QPaintDevice::PdmDepth:
        return m_image.depth();
    case QPaintDevice::PdmDpiX:
    case QPaintDevice::PdmPhysicalDpiX:
        return 100;
    case QPaintDevice::PdmDpiY:
    case QPaintDevice::PdmPhysicalDpiY:
        return 100;
    case QPaintDevice::PdmDevicePixelRatio:
        return 1;
    default:
        break;
    }
    return 0;
}
