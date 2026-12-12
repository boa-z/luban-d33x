/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef QDISPLAYTOUCHHANDLER_H
#define QDISPLAYTOUCHHANDLER_H

#include <QObject>
#include <QPointF>
#include <QTransform>
#include <QVector>
#include <QSet>
#include <QHash>
#include "qdisplaytouchdecoder.h"

class QSocketNotifier;
class QTouchDevice;

// QPA-facing touch handler: owns QTouchDevice and posts QWindowSystemInterface
// events. Protocol decoding lives in QDisplayTouchDecoder. Rotation updates
// the transform and briefly pauses delivery while the new frame is presented;
// the device and the fd are never touched.
class QDisplayTouchHandler : public QObject
{
    Q_OBJECT
public:
    QDisplayTouchHandler(const QString &deviceNode, int rotationDegrees,
                         bool invertX, bool invertY, QObject *parent = nullptr);
    ~QDisplayTouchHandler() override;

    bool isValid() const;
    void setRotation(int degrees);
    void beginRotationTransition(int degrees);
    void commitRotation(int degrees);

private slots:
    void readEvents();

private:
    void updateTransform();
    void postFrame(const QVector<QDisplayTouchPoint> &points);
    void sendCancel();
    void closeDevice();
    qreal mapPressure(int raw, Qt::TouchPointState state) const;

    QDisplayTouchDecoder *m_decoder = nullptr;
    QSocketNotifier *m_notifier = nullptr;
    QTouchDevice *m_touchDevice = nullptr;

    int m_rotationDegrees = 0;
    bool m_invertX = false;
    bool m_invertY = false;
    QTransform m_transform;
    bool m_transitioning = false;
    int m_pendingRotation = 0;
    QSet<int> m_reportedIds;
    QHash<int, QDisplayTouchPoint> m_lastRawPoints;      // last raw position seen by Qt
    QHash<int, QDisplayTouchPoint> m_transitionStates;  // states collected during transition
};

#endif // QDISPLAYTOUCHHANDLER_H
