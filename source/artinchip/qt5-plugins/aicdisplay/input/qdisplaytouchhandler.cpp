/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "qdisplaytouchhandler.h"
#include "qdisplaydebug.h"

#include <QDebug>
#include <QGuiApplication>
#include <QScreen>
#include <QSocketNotifier>
#include <QTouchDevice>
#include <QtGui/qpa/qwindowsysteminterface.h>

#include <errno.h>
#include <linux/input.h>
#include <string.h>
#include <unistd.h>

QDisplayTouchHandler::QDisplayTouchHandler(const QString &deviceNode,
                                           int rotationDegrees,
                                           bool invertX, bool invertY,
                                           QObject *parent)
    : QObject(parent)
    , m_rotationDegrees(rotationDegrees)
    , m_invertX(invertX)
    , m_invertY(invertY)
{
    setObjectName(QStringLiteral("QDisplayTouchHandler"));
    updateTransform();

    m_decoder = new QDisplayTouchDecoder;
    if (!m_decoder->open(deviceNode)) {
        delete m_decoder;
        m_decoder = nullptr;
        return;
    }

    m_touchDevice = new QTouchDevice;
    m_touchDevice->setName(m_decoder->deviceName());
    m_touchDevice->setType(QTouchDevice::TouchScreen);

    QTouchDevice::Capabilities caps =
            QTouchDevice::Position | QTouchDevice::Area;
    if (m_decoder->pressureMax() > m_decoder->pressureMin())
        caps |= QTouchDevice::Pressure;
    m_touchDevice->setCapabilities(caps);

    QWindowSystemInterface::registerTouchDevice(m_touchDevice);

    m_notifier = new QSocketNotifier(m_decoder->fd(),
                                     QSocketNotifier::Read, this);
    connect(m_notifier, SIGNAL(activated(int)),
            this, SLOT(readEvents()));

    qInfo("aicdisplay: touch device %s (%s) X=%d..%d Y=%d..%d "
          "pressure=%d..%d protocol=%s rotation=%d",
          qPrintable(deviceNode), qPrintable(m_decoder->deviceName()),
          m_decoder->minX(), m_decoder->maxX(),
          m_decoder->minY(), m_decoder->maxY(),
          m_decoder->pressureMin(), m_decoder->pressureMax(),
          m_decoder->isTypeB() ? "MT-B"
                               : (m_decoder->isSingleTouch() ? "single" : "MT-A"),
          m_rotationDegrees);
}

QDisplayTouchHandler::~QDisplayTouchHandler()
{
    closeDevice();
}

bool QDisplayTouchHandler::isValid() const
{
    return m_decoder && m_decoder->isValid();
}

void QDisplayTouchHandler::setRotation(int degrees)
{
    if (degrees != 0 && degrees != 90 && degrees != 180 && degrees != 270) {
        qWarning("aicdisplay: invalid touch rotation %d", degrees);
        return;
    }
    if (degrees == m_rotationDegrees)
        return;

    m_rotationDegrees = degrees;
    updateTransform();
    qdisplay_debug("aicdisplay: touch rotation -> %d", degrees);
}

void QDisplayTouchHandler::beginRotationTransition(int degrees)
{
    if (m_transitioning) {
        m_pendingRotation = degrees;
        return;
    }

    m_pendingRotation = degrees;
    m_transitioning = true;
    m_transitionStates.clear();

    // Snapshot active points: even if the finger does not move, they must
    // be re-delivered at commit time so the visual point follows the
    // rotated content.
    for (auto it = m_lastRawPoints.constBegin();
         it != m_lastRawPoints.constEnd(); ++it) {
        QDisplayTouchPoint p = it.value();
        p.state = Qt::TouchPointStationary;
        m_transitionStates.insert(it.key(), p);
    }
}

void QDisplayTouchHandler::commitRotation(int degrees)
{
    m_rotationDegrees = degrees;
    updateTransform();

    QVector<QDisplayTouchPoint> out;

    for (auto it = m_transitionStates.begin();
         it != m_transitionStates.end(); ++it) {
        const int id = it.key();
        QDisplayTouchPoint p = it.value();
        const bool wasReported = m_reportedIds.contains(id);

        if (p.state == Qt::TouchPointReleased) {
            // Reported gesture must end with Released; a contact that was
            // pressed and released entirely during the transition is
            // dropped (no accidental click).
            if (wasReported)
                out.append(p);
        } else {
            // Reported: force one Moved so the point follows the finger.
            // Not reported: this is a new Pressed during the transition.
            p.state = wasReported ? Qt::TouchPointMoved
                                  : Qt::TouchPointPressed;
            out.append(p);
        }
    }

    m_transitioning = false;
    m_transitionStates.clear();

    if (!out.isEmpty())
        postFrame(out);   // delivered through the new transform

    // m_reportedIds / m_lastRawPoints are maintained by postFrame().
}

void QDisplayTouchHandler::updateTransform()
{
    // Display rotates logical content clockwise by m_rotationDegrees when
    // the engine copies the backing store to the physical buffer. Touch
    // input needs the inverse transform on normalized coordinates.
    const int inputRotate = (360 - m_rotationDegrees) % 360;

    m_transform = QTransform();
    if (inputRotate != 0) {
        m_transform = QTransform::fromTranslate(0.5, 0.5)
                .rotate(inputRotate)
                .translate(-0.5, -0.5);
    }

    if (m_invertX) {
        m_transform *= QTransform::fromTranslate(0.5, 0.5)
                .scale(-1.0, 1.0)
                .translate(-0.5, -0.5);
    }
    if (m_invertY) {
        m_transform *= QTransform::fromTranslate(0.5, 0.5)
                .scale(1.0, -1.0)
                .translate(-0.5, -0.5);
    }
}

void QDisplayTouchHandler::readEvents()
{
    if (!m_decoder || !m_decoder->isValid())
        return;

    input_event events[32];

    for (;;) {
        const ssize_t n = ::read(m_decoder->fd(), events, sizeof(events));

        if (n < 0) {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                break;

            qWarning("aicdisplay: touch read %s failed: %s",
                     qPrintable(m_decoder->deviceName()), strerror(errno));
            // Deliver the cancel before unregistering and deleting the
            // device; the queued event still points at it.
            sendCancel();
            QWindowSystemInterface::flushWindowSystemEvents();
            closeDevice();
            break;
        }

        if (n == 0) {
            qWarning("aicdisplay: touch device %s closed",
                     qPrintable(m_decoder->deviceName()));
            sendCancel();
            QWindowSystemInterface::flushWindowSystemEvents();
            closeDevice();
            break;
        }

        const int count = int(n / ssize_t(sizeof(input_event)));
        QVector<QDisplayTouchFrame> frames;
        m_decoder->process(events, count, frames);

        for (const QDisplayTouchFrame &frame : frames) {
            if (frame.canceled)
                sendCancel();
            else
                postFrame(frame.points);
        }
    }
}

void QDisplayTouchHandler::postFrame(
        const QVector<QDisplayTouchPoint> &points)
{
    if (!m_touchDevice ||
        !QWindowSystemInterface::isTouchDeviceRegistered(m_touchDevice))
        return;

    if (m_transitioning) {
        // Do not deliver; keep the latest state of every contact.
        for (const QDisplayTouchPoint &point : points) {
            if (m_reportedIds.contains(point.id)) {
                m_transitionStates[point.id] = point;
            } else {
                // Pressed during the transition: decide at commit time.
                m_transitionStates.insert(point.id, point);
            }
        }
        return;
    }

    QScreen *screen = QGuiApplication::primaryScreen();
    const QRect screenRect = screen ? screen->geometry() : QRect(0, 0, 1024, 600);

    QList<QWindowSystemInterface::TouchPoint> touchPoints;

    for (const QDisplayTouchPoint &point : points) {
        const qreal nx = qBound<qreal>(
                    0.0,
                    qreal(point.x - m_decoder->minX()) /
                    qreal(qMax(1, m_decoder->maxX() - m_decoder->minX())),
                    1.0);
        const qreal ny = qBound<qreal>(
                    0.0,
                    qreal(point.y - m_decoder->minY()) /
                    qreal(qMax(1, m_decoder->maxY() - m_decoder->minY())),
                    1.0);

        const QPointF normal = m_transform.map(QPointF(nx, ny));

        QWindowSystemInterface::TouchPoint touchPoint;
        touchPoint.id = point.id;
        touchPoint.state = point.state;
        touchPoint.normalPosition = normal;
        touchPoint.pressure = mapPressure(point.pressure, point.state);
        touchPoint.area = QRectF(0, 0, 8, 8);
        touchPoint.area.moveCenter(QPointF(
                    screenRect.left() + normal.x() * (screenRect.width() - 1),
                    screenRect.top() + normal.y() * (screenRect.height() - 1)));

        touchPoints.append(touchPoint);
    }

    if (!touchPoints.isEmpty()) {
        qdisplay_debug("aicdisplay: touch frame points=%d", touchPoints.size());
        QWindowSystemInterface::handleTouchEvent(nullptr, m_touchDevice,
                                                 touchPoints);
    }

    // Track which ids Qt has seen as pressed; sendCancel()/commit rely on it.
    for (const QDisplayTouchPoint &point : points) {
        if (point.state == Qt::TouchPointReleased) {
            m_reportedIds.remove(point.id);
            m_lastRawPoints.remove(point.id);
        } else {
            m_reportedIds.insert(point.id);
            m_lastRawPoints[point.id] = point;
        }
    }
}

qreal QDisplayTouchHandler::mapPressure(int raw,
                                       Qt::TouchPointState state) const
{
    if (!m_decoder)
        return 0.0;

    if (m_decoder->pressureMax() <= m_decoder->pressureMin())
        return state == Qt::TouchPointReleased ? 0.0 : 1.0;

    const qreal p = qBound<qreal>(
                0.0,
                qreal(raw - m_decoder->pressureMin()) /
                qreal(m_decoder->pressureMax() - m_decoder->pressureMin()),
                1.0);
    return state == Qt::TouchPointReleased ? 0.0 : p;
}

void QDisplayTouchHandler::sendCancel()
{
    if (m_touchDevice &&
        QWindowSystemInterface::isTouchDeviceRegistered(m_touchDevice)) {
        QWindowSystemInterface::handleTouchCancelEvent(nullptr, m_touchDevice);
    }
    m_reportedIds.clear();
    m_lastRawPoints.clear();
    m_transitionStates.clear();
}

void QDisplayTouchHandler::closeDevice()
{
    if (m_notifier) {
        m_notifier->setEnabled(false);
        m_notifier->deleteLater();
        m_notifier = nullptr;
    }

    if (m_touchDevice) {
        // Qt may already have dropped the device list at application exit;
        // unregister only if needed, but always free our own object.
        if (QWindowSystemInterface::isTouchDeviceRegistered(m_touchDevice))
            QWindowSystemInterface::unregisterTouchDevice(m_touchDevice);
        delete m_touchDevice;
        m_touchDevice = nullptr;
    }

    delete m_decoder;
    m_decoder = nullptr;
}
