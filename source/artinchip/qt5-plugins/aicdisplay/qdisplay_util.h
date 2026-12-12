/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef QDISPLAY_UTIL_H
#define QDISPLAY_UTIL_H

#include <QImage>
#include <QPainter>
#include <QRect>
#include <QSize>
#include <QByteArray>
#include <QDebug>
#include <video/mpp_types.h>

#include <sys/ioctl.h>
#include <linux/ioctl.h>
#include <linux/dma-buf.h>
#include <time.h>

//#define QDISP_PERF_ENABLE

// Qt paints the root widget's background with CompositionMode_Source
// ("copy alpha straight in", qwidget.cpp): the destination is replaced,
// alpha included. For an opaque source that is what SourceOver computes
// too, so the hardware may take its overwrite path instead of rasterizing
// the window on the CPU.
//
// |srcFormat| is the format the hardware would read: one with an alpha
// channel can hold a semi-transparent pixel, one without cannot.
inline bool qdisplay_source_is_opaque_copy(QPainter::CompositionMode mode,
                                           QImage::Format srcFormat,
                                           qreal opacity)
{
    const bool sourceHasAlpha = (srcFormat == QImage::Format_ARGB32
                                 || srcFormat == QImage::Format_ARGB32_Premultiplied);
    return mode == QPainter::CompositionMode_Source
        && !sourceHasAlpha && opacity >= 1.0;
}

// Screen rotation in degrees, clockwise. Only right angles are valid.
inline int qdisplay_rotation_from_env()
{
    const int degrees = qgetenv("QT5_QDISPLAY_ROTATION").toInt();
    if (degrees != 0 && degrees != 90 && degrees != 180 && degrees != 270) {
        qWarning("QT5_QDISPLAY_ROTATION=%d invalid, using 0", degrees);
        return 0;
    }
    return degrees;
}

// Maps a rect in Qt logical (backing store / window) coordinates onto
// the physical back buffer when the content is rotated clockwise by
// `degrees` on screen. The rotated rect stays axis-aligned for all
// right angles; the physical buffer size is the logical screen size
// rotated by the same amount, so no physical size is needed here.
inline QRect qdisplay_rotate_rect(int degrees, const QRect &r,
                                 const QSize &logicalScreen)
{
    const int W = logicalScreen.width();
    const int H = logicalScreen.height();

    switch ((degrees / 90) & 3) {
    case 0:
        return r;
    case 1:
        /* 90 deg clockwise: (x, y) -> (H - 1 - y, x) */
        return QRect(H - r.y() - r.height(), r.x(),
                     r.height(), r.width());
    case 2:
        /* 180 deg: (x, y) -> (W - 1 - x, H - 1 - y) */
        return QRect(W - r.x() - r.width(), H - r.y() - r.height(),
                     r.width(), r.height());
    default:
        /* 270 deg clockwise: (x, y) -> (y, W - 1 - x) */
        return QRect(r.y(), W - r.x() - r.width(),
                     r.height(), r.width());
    }
}

// Qt::ScreenOrientation for a clockwise content rotation of `degrees`
// on a panel whose native orientation is landscape or portrait.
// Qt's orientation ring steps 90 degrees per entry; a rotation of 90
// or 270 maps to Portrait/InvertedPortrait (or the landscape pair for
// portrait panels), which is all Qt::angleBetween() can express.
inline Qt::ScreenOrientation qdisplay_orientation(int degrees,
                                                  bool baseLandscape)
{
    static const Qt::ScreenOrientation ring[] = {
        Qt::LandscapeOrientation,
        Qt::PortraitOrientation,
        Qt::InvertedLandscapeOrientation,
        Qt::InvertedPortraitOrientation,
    };
    const int start = baseLandscape ? 0 : 1;
    return ring[(start + degrees / 90) & 3];
}

// Physical address of a dma-buf fd. Kernel-side ioctl
// (CONFIG_ARCH_ARTINCHIP, dma-buf.c)
inline bool qdisplay_dma_buf_phy(int fd, unsigned int *phy)
{
    if (fd < 0 || !phy)
        return false;
    return ioctl(fd, DMA_BUF_IOCTL_GET_PHY_ADDR, phy) == 0;
}

// Paint engine override: QT5_QDISPLAY_PAINT_ENGINE=0 forces CPU raster.
inline bool qdisplay_cpu_raster_mode()
{
    return qgetenv("QT5_QDISPLAY_PAINT_ENGINE") == "0";
}

// Projective image transforms (a QTransform with a perspective row) are
// mapped through the hardware by default; QT5_QDISPLAY_PROJECTIVE=0
// forces the CPU raster path so the same frame can be compared against
// the hardware mapping.
inline bool qdisplay_projective_enabled()
{
    return qgetenv("QT5_QDISPLAY_PROJECTIVE") != "0";
}

// QT5_QDISPLAY_PATH_CPU=1 rasterizes every path on the CPU, so a drawing
// the hardware turns into a vector path can be compared against the same
// drawing done by Qt's rasterizer.
inline bool qdisplay_path_cpu_mode()
{
    return qgetenv("QT5_QDISPLAY_PATH_CPU") == "1";
}

// QT5_QDISPLAY_DUMP=1 enables on-demand dumps of the backing store --
// the layer's own buffer, before anything composites it. Touching
// /tmp/qdisp.request asks for one, and it is written during a flush(),
// so a window that is not repainting has to be poked first.
inline bool qdisplay_dump_enabled()
{
    return qgetenv("QT5_QDISPLAY_DUMP") == "1";
}

#ifdef QDISP_PERF_ENABLE
#define QDISP_PERF(stmt)  stmt
#else
#define QDISP_PERF(stmt)  do { } while (0)
#endif

// Declares a QDispPerf named |name|, accumulating into |acc|. The
// accumulator is named here rather than at the declaration: it is a member
// of a struct that does not exist when the switch is off.
#if defined(QDISP_PERF_ENABLE)
#define QDISP_PERF_TIMER(name, acc)  QDispPerf name(&(acc))
#else
#define QDISP_PERF_TIMER(name, acc)  QDispPerf name(nullptr)
#endif

// Monotonic nanosecond clock, for the diagnostics below.
inline int64_t qdisp_now_ns()
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

// Adds its own lifetime to a counter when it goes out of scope, so a
// function with several exits still accounts for the whole call; stop()
// ends the measurement early for a stretch that does not end at a brace.
// With the switch off this is an empty class -- no members, empty inline
// methods -- and the compiler drops it, the clock call included, along
// with the declaration itself.
class QDispPerf
{
public:
#ifdef QDISP_PERF_ENABLE
    explicit QDispPerf(int64_t *acc)
        : m_acc(acc), m_t0(qdisp_now_ns()) {}
    void stop()
    {
        if (m_acc) {
            *m_acc += qdisp_now_ns() - m_t0;
            m_acc = nullptr;   // a second stop(), or the destructor, is a no-op
        }
    }
    ~QDispPerf() { stop(); }

private:
    int64_t *m_acc = nullptr;
    int64_t m_t0 = 0;
#else
    explicit QDispPerf(int64_t *) {}
    void stop() {}
#endif
};

// How much of the measuring build's trace to print, from
// QT5_QDISPLAY_PERF_TRACE -- several hundred lines a second at the upper
// levels, so send those to a file, not a serial console:
//   0 or unset  the per-second summary alone, which is what a timing run
//               wants
//   1           adds the per-op and per-frame lines; the hardware still
//               runs per batch, so the timings stay those of a real run
//   2           and drains the hardware after every task, which is what
//               gives each line its own hardware time -- at the cost of
//               turning the batch into a chain of synchronous waits
inline int qdisp_perf_trace()
{
#ifdef QDISP_PERF_ENABLE
    static const int level = qgetenv("QT5_QDISPLAY_PERF_TRACE").toInt();
    return level;
#else
    return 0;
#endif
}

inline enum mpp_pixel_format mpp_format_from_qimage(QImage::Format fmt)
{
    switch (fmt) {
    case QImage::Format_ARGB32:
    case QImage::Format_ARGB32_Premultiplied:
        return MPP_FMT_ARGB_8888;
    case QImage::Format_RGB32:
        return MPP_FMT_XRGB_8888;
    // 24 bpp is the one family where the DRM/MPP names run opposite to
    // Qt's byte order: DRM_FORMAT_BGR888 is [23:0] B:G:R little-endian,
    // so the bytes in memory are R,G,B -- exactly what
    // QImage::Format_RGB888 stores. MPP_FMT_RGB_888 would be B,G,R.
    case QImage::Format_RGB888:
        return MPP_FMT_BGR_888;
    case QImage::Format_RGB16:
        return MPP_FMT_RGB_565;
    default:
        return MPP_FMT_ARGB_8888;
    }
}

#endif // QDISPLAY_UTIL_H
