/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef QDISPLAYTOUCHDECODER_H
#define QDISPLAYTOUCHDECODER_H

#include <QMap>
#include <QString>
#include <QVector>
#include <Qt>

struct input_event;

struct QDisplayTouchPoint
{
    int id = -1;
    int x = 0;
    int y = 0;
    int pressure = 0;
    Qt::TouchPointState state = Qt::TouchPointStationary;
};

struct QDisplayTouchFrame
{
    QVector<QDisplayTouchPoint> points;
    bool canceled = false;
};

// Pure evdev protocol decoder: no QTouchDevice, no QWindowSystemInterface.
// The handler owns the fd/QSocketNotifier and turns frames into Qt events.
class QDisplayTouchDecoder
{
public:
    QDisplayTouchDecoder() = default;
    ~QDisplayTouchDecoder();

    bool open(const QString &deviceNode);
    void close();

    bool isValid() const { return m_fd >= 0; }
    int fd() const { return m_fd; }
    QString deviceName() const { return m_deviceName; }

    int minX() const { return m_minX; }
    int maxX() const { return m_maxX; }
    int minY() const { return m_minY; }
    int maxY() const { return m_maxY; }
    int pressureMin() const { return m_pressureMin; }
    int pressureMax() const { return m_pressureMax; }
    bool isTypeB() const { return m_typeB; }
    bool isSingleTouch() const { return m_singleTouch; }

    void process(const input_event *events, int count,
                 QVector<QDisplayTouchFrame> &frames);

private:
    Q_DISABLE_COPY(QDisplayTouchDecoder)

    struct Slot
    {
        int id = -1;
        int x = 0;
        int y = 0;
        int pressure = 0;
        Qt::TouchPointState state = Qt::TouchPointStationary;
        bool active = false;
        bool xValid = false;
        bool yValid = false;
        bool reported = false;
    };

    void processEvent(const input_event &event,
                      QVector<QDisplayTouchFrame> &frames);
    void reportFrame(QVector<QDisplayTouchFrame> &frames);
    void cancelFrame(QVector<QDisplayTouchFrame> &frames);

    int m_fd = -1;
    QString m_deviceName;

    bool m_singleTouch = false;
    bool m_typeB = false;
    int m_currentSlot = 0;
    QMap<int, Slot> m_slots;
    bool m_btnTouch = false;
    int m_singleX = 0;
    int m_singleY = 0;
    int m_singlePressure = 0;

    int m_minX = 0;
    int m_maxX = 1;
    int m_minY = 0;
    int m_maxY = 1;
    int m_pressureMin = 0;
    int m_pressureMax = 0;
};

#endif // QDISPLAYTOUCHDECODER_H
