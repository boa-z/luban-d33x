/*
 * Copyright (C) 2026 ArtinChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef IMAGECACHE_H
#define IMAGECACHE_H

#include <QImage>
#include <QCache>
#include <QString>

/*
 * Decoded-image cache keyed by file path.
 *
 * The decoded QImage (a DMA-BUF backed image when the aicimage MPP
 * hardware plugin decodes it) is kept alive so that image switches and
 * repeated draws never re-decode the same file. QImage is implicitly
 * shared: load() returns a reference-counted handle, all users draw
 * the same pixels with no copy.
 *
 * The cache is bounded by a byte cost (QCache evicts the least
 * recently used entries past the limit). Single-threaded use only
 * (the Qt GUI thread), like the rest of the test app.
 *
 * Set enabled=false to decode on every load() — a decode-path stress
 * test for the image plugin.
 */
class ImageCache
{
public:
    explicit ImageCache(int maxBytes = 10 * 1024 * 1024, bool enabled = true);

    // Returns the image for |path|, decoding it on a miss (or always,
    // when disabled). A null QImage means the file failed to decode.
    QImage load(const QString &path);

    void setEnabled(bool enabled) { m_enabled = enabled; }
    bool isEnabled() const { return m_enabled; }
    int maxBytes() const { return m_cache.maxCost(); }
    int totalBytes() const { return m_cache.totalCost(); }
    void clear() { m_cache.clear(); }

private:
    static QImage decode(const QString &path);
    static int imageBytes(const QImage &img);

    QCache<QString, QImage> m_cache;
    bool m_enabled;
};

#endif // IMAGECACHE_H
