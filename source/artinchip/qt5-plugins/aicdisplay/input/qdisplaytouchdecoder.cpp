/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "qdisplaytouchdecoder.h"
#include "qdisplaydebug.h"

#include <QDebug>

#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace {

enum { LongBits = 8 * sizeof(unsigned long) };

inline bool testBit(const unsigned long *bits, int bit)
{
    return (bits[bit / LongBits] >> (bit % LongBits)) & 1UL;
}

} // namespace

QDisplayTouchDecoder::~QDisplayTouchDecoder()
{
    close();
}

bool QDisplayTouchDecoder::open(const QString &deviceNode)
{
    close();

    m_fd = ::open(deviceNode.toLocal8Bit().constData(),
                  O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (m_fd < 0) {
        qWarning("aicdisplay: cannot open touch device %s: %s",
                 qPrintable(deviceNode), strerror(errno));
        return false;
    }

    char name[256];
    memset(name, 0, sizeof(name));
    if (ioctl(m_fd, EVIOCGNAME(sizeof(name) - 1), name) >= 0)
        m_deviceName = QString::fromLocal8Bit(name);
    if (m_deviceName.isEmpty())
        m_deviceName = QStringLiteral("touch");

    unsigned long absBits[(ABS_CNT + LongBits - 1) / LongBits] = {};
    unsigned long keyBits[(KEY_CNT + LongBits - 1) / LongBits] = {};
    if (ioctl(m_fd, EVIOCGBIT(EV_ABS, sizeof(absBits)), absBits) < 0
            || ioctl(m_fd, EVIOCGBIT(EV_KEY, sizeof(keyBits)), keyBits) < 0) {
        qWarning("aicdisplay: %s: cannot read capability bits: %s",
                 qPrintable(deviceNode), strerror(errno));
        close();
        return false;
    }

    const bool hasMtX = testBit(absBits, ABS_MT_POSITION_X);
    const bool hasMtY = testBit(absBits, ABS_MT_POSITION_Y);
    m_typeB = testBit(absBits, ABS_MT_SLOT) &&
              testBit(absBits, ABS_MT_TRACKING_ID);
    m_singleTouch = !hasMtX;

    if (!m_singleTouch && !m_typeB) {
        qWarning("aicdisplay: %s uses MT protocol A; "
                 "falling back to single-touch",
                 qPrintable(deviceNode));
        m_singleTouch = true;
    }

    if (m_singleTouch) {
        const bool hasSingleAxes =
                testBit(absBits, ABS_X) && testBit(absBits, ABS_Y) &&
                testBit(keyBits, BTN_TOUCH);
        if (!hasSingleAxes) {
            qWarning("aicdisplay: %s has no supported touch axes",
                     qPrintable(deviceNode));
            close();
            return false;
        }
    } else if (!(hasMtX && hasMtY)) {
        qWarning("aicdisplay: %s has no valid MT axes",
                 qPrintable(deviceNode));
        close();
        return false;
    }

    input_absinfo info;
    const int xCode = m_singleTouch ? ABS_X : ABS_MT_POSITION_X;
    const int yCode = m_singleTouch ? ABS_Y : ABS_MT_POSITION_Y;

    memset(&info, 0, sizeof(info));
    if (ioctl(m_fd, EVIOCGABS(xCode), &info) < 0 ||
        info.maximum <= info.minimum) {
        qWarning("aicdisplay: %s has no valid X range", qPrintable(deviceNode));
        close();
        return false;
    }
    m_minX = info.minimum;
    m_maxX = info.maximum;

    memset(&info, 0, sizeof(info));
    if (ioctl(m_fd, EVIOCGABS(yCode), &info) < 0 ||
        info.maximum <= info.minimum) {
        qWarning("aicdisplay: %s has no valid Y range", qPrintable(deviceNode));
        close();
        return false;
    }
    m_minY = info.minimum;
    m_maxY = info.maximum;

    m_pressureMin = 0;
    m_pressureMax = 0;
    memset(&info, 0, sizeof(info));
    if (ioctl(m_fd, EVIOCGABS(ABS_MT_PRESSURE), &info) >= 0 &&
        info.maximum > info.minimum) {
        m_pressureMin = info.minimum;
        m_pressureMax = info.maximum;
    } else {
        memset(&info, 0, sizeof(info));
        if (ioctl(m_fd, EVIOCGABS(ABS_PRESSURE), &info) >= 0 &&
            info.maximum > info.minimum) {
            m_pressureMin = info.minimum;
            m_pressureMax = info.maximum;
        }
    }

    return true;
}

void QDisplayTouchDecoder::close()
{
    if (m_fd >= 0) {
        ::close(m_fd);
        m_fd = -1;
    }

    m_deviceName.clear();
    m_typeB = false;
    m_singleTouch = false;
    m_currentSlot = 0;
    m_slots.clear();
    m_btnTouch = false;
    m_singleX = 0;
    m_singleY = 0;
    m_singlePressure = 0;
    m_minX = 0; m_maxX = 1;
    m_minY = 0; m_maxY = 1;
    m_pressureMin = 0; m_pressureMax = 0;
}

void QDisplayTouchDecoder::process(const input_event *events, int count,
                                   QVector<QDisplayTouchFrame> &frames)
{
    if (!events || count <= 0)
        return;

    for (int i = 0; i < count; ++i)
        processEvent(events[i], frames);
}

void QDisplayTouchDecoder::processEvent(const input_event &event,
                                        QVector<QDisplayTouchFrame> &frames)
{
    if (event.type == EV_ABS) {
        if (m_singleTouch) {
            Slot &slot = m_slots[0];
            switch (event.code) {
            case ABS_X:
                m_singleX = qBound(m_minX, event.value, m_maxX);
                slot.x = m_singleX;
                slot.xValid = true;
                if (slot.active && slot.state == Qt::TouchPointStationary)
                    slot.state = Qt::TouchPointMoved;
                break;
            case ABS_Y:
                m_singleY = qBound(m_minY, event.value, m_maxY);
                slot.y = m_singleY;
                slot.yValid = true;
                if (slot.active && slot.state == Qt::TouchPointStationary)
                    slot.state = Qt::TouchPointMoved;
                break;
            case ABS_PRESSURE:
                m_singlePressure = event.value;
                slot.pressure = event.value;
                break;
            default:
                break;
            }
            return;
        }

        switch (event.code) {
        case ABS_MT_SLOT:
            m_currentSlot = event.value;
            break;
        case ABS_MT_TRACKING_ID: {
            Slot &slot = m_slots[m_currentSlot];
            if (event.value < 0) {
                if (slot.active) {
                    slot.state = Qt::TouchPointReleased;
                    slot.active = false;
                    // Coordinates are only used for the release report.
                    // A new contact must provide fresh X/Y.
                    slot.xValid = false;
                    slot.yValid = false;
                }
            } else {
                if (slot.active && slot.id == event.value)
                break; // duplicate tracking id

                // A slot may be reused by a new contact. Do not carry
                // the previous contact's coordinates into it.
                if (slot.id >= 0 || slot.state == Qt::TouchPointReleased) {
                    slot.xValid = false;
                    slot.yValid = false;
                }
                slot.id = event.value;
                slot.active = true;
                slot.state = Qt::TouchPointPressed;
                slot.reported = false;
            }
            break;
        }
        case ABS_MT_POSITION_X: {
            Slot &slot = m_slots[m_currentSlot];
            slot.x = qBound(m_minX, event.value, m_maxX);
            slot.xValid = true;
            if (slot.active && slot.state == Qt::TouchPointStationary)
                slot.state = Qt::TouchPointMoved;
            break;
        }
        case ABS_MT_POSITION_Y: {
            Slot &slot = m_slots[m_currentSlot];
            slot.y = qBound(m_minY, event.value, m_maxY);
            slot.yValid = true;
            if (slot.active && slot.state == Qt::TouchPointStationary)
                slot.state = Qt::TouchPointMoved;
            break;
        }
        case ABS_MT_PRESSURE:
            m_slots[m_currentSlot].pressure = event.value;
            break;
        default:
            break;
        }
        return;
    }

    if (m_singleTouch && event.type == EV_KEY && event.code == BTN_TOUCH) {
        Slot &slot = m_slots[0];
        if (event.value) {
            m_btnTouch = true;
            slot.id = 0;
            slot.x = m_singleX;
            slot.y = m_singleY;
            slot.pressure = m_singlePressure;
            slot.active = true;
            slot.state = Qt::TouchPointPressed;
            slot.reported = false;
        } else {
            m_btnTouch = false;
            if (slot.active) {
                slot.state = Qt::TouchPointReleased;
                slot.active = false;
                slot.xValid = false;
                slot.yValid = false;
            }
        }
        return;
    }

    if (event.type == EV_SYN) {
        if (event.code == SYN_REPORT)
            reportFrame(frames);
        else if (event.code == SYN_DROPPED)
            cancelFrame(frames);
    }
}

void QDisplayTouchDecoder::reportFrame(QVector<QDisplayTouchFrame> &frames)
{
    QDisplayTouchFrame frame;
    QVector<int> releasedSlots;

    for (QMap<int, Slot>::iterator it = m_slots.begin();
         it != m_slots.end(); ++it) {
        Slot &slot = it.value();

        if (slot.id < 0)
            continue;
        if (!slot.active && slot.state != Qt::TouchPointReleased)
            continue;

        if (slot.state == Qt::TouchPointReleased) {
            // Only report a release for a contact that was actually
            // delivered to Qt. A contact that never had both axes is
            // dropped entirely (no ghost release at 0,0).
            if (slot.reported) {
                QDisplayTouchPoint point;
                point.id = slot.id;
                point.x = slot.x;
                point.y = slot.y;
                point.pressure = slot.pressure;
                point.state = Qt::TouchPointReleased;
                frame.points.append(point);
            }
            releasedSlots.append(it.key());
            continue;
        }

        // Never emit a contact until both axes have been seen for this
        // contact. Otherwise a missing axis would use the default 0 and
        // appear as a point on the screen edge.
        if (!slot.xValid || !slot.yValid) {
            qdisplay_debug("aicdisplay: skip incomplete contact %d",
                           slot.id);
            continue;
        }

        QDisplayTouchPoint point;
        point.id = slot.id;
        point.x = slot.x;
        point.y = slot.y;
        point.pressure = slot.pressure;
        point.state = slot.state;
        frame.points.append(point);

        slot.reported = true;
        slot.state = Qt::TouchPointStationary;
    }

    for (int slot : releasedSlots)
        m_slots.remove(slot);

    if (!frame.points.isEmpty())
        frames.append(frame);
}

void QDisplayTouchDecoder::cancelFrame(QVector<QDisplayTouchFrame> &frames)
{
    QDisplayTouchFrame frame;
    frame.canceled = true;
    frames.append(frame);

    m_slots.clear();
    m_btnTouch = false;
}
