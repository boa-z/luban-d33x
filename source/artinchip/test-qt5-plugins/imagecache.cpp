/*
 * Copyright (C) 2026 ArtinChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#include "imagecache.h"

#include <QImageReader>
#include <QDebug>

ImageCache::ImageCache(int maxBytes, bool enabled)
    : m_enabled(enabled)
{
    m_cache.setMaxCost(maxBytes);
}

QImage ImageCache::load(const QString &path)
{
    if (m_enabled) {
        if (const QImage *cached = m_cache.object(path))
            return *cached;   // shared handle, no pixel copy
    }

    QImage img = decode(path);
    if (img.isNull())
        return img;

    if (m_enabled)
        m_cache.insert(path, new QImage(img), imageBytes(img));
    return img;
}

QImage ImageCache::decode(const QString &path)
{
    // QImageReader → image format plugins; the aicimage (MPP hardware)
    // plugin returns a DMA-BUF backed QImage when it decodes the file.
    QImageReader reader(path);
    QImage img = reader.read();
    if (img.isNull())
        qWarning("ImageCache: %s failed: %s", qPrintable(path),
                 qPrintable(reader.errorString()));
    return img;
}

int ImageCache::imageBytes(const QImage &img)
{
    // Actual backing store size (may include per-line padding).
    return img.bytesPerLine() * img.height();
}
