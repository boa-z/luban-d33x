/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * aic_cube_touch - touch/mouse driven cube view.
 */

#include "cubeview.h"

#include <QDebug>
#include <QEvent>
#include <QFileInfo>
#include <QFont>
#include <QHideEvent>
#include <QFontMetrics>
#include <QImageReader>
#include <QLineF>
#include <QMouseEvent>
#include <QPainter>
#include <QTimer>
#include <QTouchEvent>

#include <cmath>

namespace {

// Rotation per dragged pixel, and how fast the spin decays after release.
const qreal kDegreesPerPixel = 0.45;
const qreal kMaxVelocity = 900.0;      // degrees/second
const qreal kInertiaDamping = 0.90;    // per 16 ms tick
const qreal kInertiaStop = 20.0;       // degrees/second
const qreal kPitchLimit = 85.0;        // keep the top/bottom readable

const char *const kFaceFiles[6] = {
    "cube_front.png", "cube_back.png", "cube_right.png",
    "cube_left.png", "cube_top.png", "cube_bottom.png",
};

} // namespace

CubeView::CubeView(QWidget *parent)
    : QWidget(parent)
{
    setAttribute(Qt::WA_AcceptTouchEvents);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setFocusPolicy(Qt::StrongFocus);

    m_inertiaTimer = new QTimer(this);
    m_inertiaTimer->setInterval(16);
    connect(m_inertiaTimer, &QTimer::timeout, this, [this]() { tickInertia(); });

    m_fpsTimer = new QTimer(this);
    m_fpsTimer->setInterval(1000);
    connect(m_fpsTimer, &QTimer::timeout, this, [this]() {
        const qint64 elapsed = m_clock.restart();
        m_fps = elapsed > 0 ? m_frames * 1000.0 / elapsed : 0.0;
        m_frames = 0;
        update();
    });
    m_fpsTimer->start();
    m_clock.start();
}

CubeView::~CubeView() = default;

void CubeView::loadTextures(const QString &imageDir)
{
    /* The six faces ship with the demo (media/touch) and the caller hands
     * the directory in, so there is no search list left to walk; a missing
     * directory falls through to the generated faces below. */
    QStringList dirs;
    if (!imageDir.isEmpty())
        dirs << imageDir;

    int loaded = 0;
    int generated = 0;
    QString loadedFrom;

    for (int face = 0; face < 6; ++face) {
        QImage image;
        for (const QString &dir : dirs) {
            const QString path = dir + QLatin1Char('/') + QLatin1String(kFaceFiles[face]);
            if (!QFileInfo::exists(path))
                continue;
            // QImageReader, not QImage::load(): on the board the aicimage
            // plugin can hand back a DMA-BUF backed image, which is what
            // lets the ArtVG engine map a projective quad in hardware.
            QImageReader reader(path);
            image = reader.read();
            if (image.isNull()) {
                qWarning("aic_cube_touch: %s failed: %s", qPrintable(path),
                         qPrintable(reader.errorString()));
                continue;
            }
            if (loadedFrom.isEmpty())
                loadedFrom = dir;
            break;
        }

        if (image.isNull()) {
            image = fallbackFace(face);
            ++generated;
        } else {
            ++loaded;
        }
        m_renderer.setFaceImage(face, image);
    }

    m_textureNote = QStringLiteral("贴图：载入 %1 张，生成 %2 张")
            .arg(loaded).arg(generated);
    if (!loadedFrom.isEmpty())
        qInfo("aic-qt5-demo: textures from %s", qPrintable(loadedFrom));
    qInfo("aic-qt5-demo: %s", qPrintable(m_textureNote));
    update();
}

QImage CubeView::fallbackFace(int face) const
{
    static const char *const labels[6] = {
        "FRONT", "BACK", "RIGHT", "LEFT", "TOP", "BOTTOM",
    };
    static const QColor colors[6] = {
        QColor(54, 110, 190), QColor(190, 80, 70), QColor(70, 160, 100),
        QColor(170, 120, 60), QColor(130, 90, 180), QColor(80, 140, 160),
    };

    const int side = 256;
    QImage image(side, side, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);

    QPainter p(&image);
    QLinearGradient gradient(0, 0, side, side);
    const QColor base = colors[face % 6];
    gradient.setColorAt(0.0, base.lighter(125));
    gradient.setColorAt(1.0, base.darker(140));
    p.fillRect(image.rect(), gradient);

    // A simple 4x4 grid makes the perspective visible while sliding.
    p.setPen(QPen(QColor(255, 255, 255, 60), 2));
    for (int i = 1; i < 4; ++i) {
        const int at = i * side / 4;
        p.drawLine(at, 0, at, side);
        p.drawLine(0, at, side, at);
    }

    p.setPen(QPen(QColor(255, 255, 255, 180), 4));
    p.drawRect(2, 2, side - 4, side - 4);

    QFont font = p.font();
    font.setPixelSize(44);
    font.setBold(true);
    p.setFont(font);
    p.setPen(Qt::white);
    p.drawText(image.rect(), Qt::AlignCenter,
               QLatin1String(labels[face % 6]));
    p.end();

    return image;
}

bool CubeView::event(QEvent *event)
{
    switch (event->type()) {
    case QEvent::TouchBegin:
    case QEvent::TouchUpdate:
    case QEvent::TouchEnd:
    case QEvent::TouchCancel:
        handleTouch(static_cast<QTouchEvent *>(event));
        return true;
    default:
        break;
    }
    return QWidget::event(event);
}

void CubeView::handleTouch(QTouchEvent *event)
{
    const QList<QTouchEvent::TouchPoint> points = event->touchPoints();

    if (event->type() == QEvent::TouchCancel) {
        if (m_dragging)
            endDrag(false);
        cancelDrag();
        return;
    }

    if (event->type() == QEvent::TouchBegin) {
        if (m_dragging) {
            // A new sequence cannot start while an old drag is still
            // flagged: this means a release was lost.  Recover instead
            // of ignoring every future touch until the app restarts.
            qWarning("aic_cube_touch: stale drag at TouchBegin; clearing");
            cancelDrag();
        }
        for (const QTouchEvent::TouchPoint &point : points) {
            if (point.state() != Qt::TouchPointPressed)
                continue;
            m_touchId = point.id();
            beginDrag(point.pos());
            break;   // only the first finger drives the cube
        }
        return;
    }

    if (event->type() == QEvent::TouchUpdate) {
        if (!m_dragging)
            return;
        for (const QTouchEvent::TouchPoint &point : points) {
            if (point.id() != m_touchId)
                continue;
            if (point.state() == Qt::TouchPointReleased) {
                // With another finger still down Qt sends a TouchUpdate
                // (not TouchEnd) when the tracked finger lifts.  Hand
                // the drag over to a remaining contact, or end it.  Not
                // doing this leaves m_dragging set and every future
                // TouchBegin is ignored until the process restarts.
                int nextId = -1;
                QPointF nextPos;
                for (const QTouchEvent::TouchPoint &other : points) {
                    if (other.id() != point.id()
                            && other.state() != Qt::TouchPointReleased) {
                        nextId = other.id();
                        nextPos = other.pos();
                        break;
                    }
                }
                endDrag(nextId < 0);
                if (nextId >= 0) {
                    m_touchId = nextId;
                    beginDrag(nextPos);
                }
            } else if (point.state() == Qt::TouchPointMoved) {
                // Only real movement updates the angles; a Stationary
                // point would compute a zero delta and wipe velocity.
                dragTo(point.pos());
            }
            break;
        }
        return;
    }

    if (event->type() == QEvent::TouchEnd) {
        if (!m_dragging)
            return;
        // The whole sequence is over.  Always terminate the drag, even
        // when the tracked id's release arrived in an earlier update or
        // is missing from the final point list.
        endDrag(true);
    }
}

void CubeView::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        beginDrag(event->pos());
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void CubeView::mouseMoveEvent(QMouseEvent *event)
{
    if (m_dragging && (event->buttons() & Qt::LeftButton)) {
        dragTo(event->pos());
        event->accept();
        return;
    }
    QWidget::mouseMoveEvent(event);
}

void CubeView::mouseReleaseEvent(QMouseEvent *event)
{
    if (m_dragging && event->button() == Qt::LeftButton) {
        endDrag(true);
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void CubeView::cancelDrag()
{
    m_inertiaTimer->stop();
    m_velocityX = 0.0;
    m_velocityY = 0.0;
    m_dragging = false;
    m_touchId = -1;
}

void CubeView::beginDrag(const QPointF &pos)
{
    m_dragging = true;
    m_lastPos = pos;
    m_pressPos = pos;
    m_dragDistance = 0.0;
    m_lastMoveMs = m_clock.elapsed();
    m_velocityX = 0.0;
    m_velocityY = 0.0;
    m_inertiaTimer->stop();
}

void CubeView::dragTo(const QPointF &pos)
{
    if (!m_dragging)
        return;

    const QPointF delta = pos - m_lastPos;
    const qint64 now = m_clock.elapsed();
    const qint64 dt = qMax<qint64>(1, now - m_lastMoveMs);

    m_angleY += delta.x() * kDegreesPerPixel;
    m_angleX += delta.y() * kDegreesPerPixel;
    clampPitch();
    normalizeYaw();

    // deg/s, used to keep the spin going after the finger lifts.
    m_velocityY = qBound<qreal>(-kMaxVelocity,
                                delta.x() * kDegreesPerPixel * 1000.0 / dt,
                                kMaxVelocity);
    m_velocityX = qBound<qreal>(-kMaxVelocity,
                                delta.y() * kDegreesPerPixel * 1000.0 / dt,
                                kMaxVelocity);

    m_dragDistance = qMax<qreal>(m_dragDistance,
                                 QLineF(m_pressPos, pos).length());
    m_lastPos = pos;
    m_lastMoveMs = now;
    update();
}

void CubeView::endDrag(bool startInertia)
{
    m_dragging = false;
    m_touchId = -1;

    // A finger that stopped before lifting should not keep spinning.
    if (m_clock.elapsed() - m_lastMoveMs > 120) {
        m_velocityX = 0.0;
        m_velocityY = 0.0;
    }

    if (startInertia &&
        qAbs(m_velocityX) + qAbs(m_velocityY) > 40.0) {
        m_inertiaTimer->start();
    } else {
        m_velocityX = 0.0;
        m_velocityY = 0.0;
    }

    // Double tap (both taps with almost no movement) restores the view.
    const qint64 now = m_clock.elapsed();
    if (m_dragDistance < 8.0) {
        if (now - m_lastTapMs < 350 &&
            QLineF(m_lastTapPos, m_pressPos).length() < 40.0) {
            resetView();
            m_lastTapMs = -1000000;
        } else {
            m_lastTapMs = now;
            m_lastTapPos = m_pressPos;
        }
    }
}

void CubeView::tickInertia()
{
    if (m_dragging) {
        m_inertiaTimer->stop();
        return;
    }

    const qreal step = m_inertiaTimer->interval() / 1000.0;
    m_angleY += m_velocityY * step;
    m_angleX += m_velocityX * step;
    clampPitch();
    normalizeYaw();

    m_velocityY *= kInertiaDamping;
    m_velocityX *= kInertiaDamping;

    if (qAbs(m_velocityX) + qAbs(m_velocityY) < kInertiaStop) {
        m_velocityX = 0.0;
        m_velocityY = 0.0;
        m_inertiaTimer->stop();
    }
    update();
}

void CubeView::clampPitch()
{
    if (m_angleX < -kPitchLimit) {
        m_angleX = -kPitchLimit;
        if (m_velocityX < 0)
            m_velocityX = 0;
    } else if (m_angleX > kPitchLimit) {
        m_angleX = kPitchLimit;
        if (m_velocityX > 0)
            m_velocityX = 0;
    }
}

void CubeView::normalizeYaw()
{
    m_angleY = std::fmod(m_angleY, 360.0);
    if (m_angleY < 0)
        m_angleY += 360.0;
}

void CubeView::resetView()
{
    // Reset must also abandon any in-flight drag, otherwise the next
    // TouchBegin is ignored by the m_dragging guard and only a restart
    // of the process appears to recover the cube test.
    cancelDrag();
    m_angleX = 20.0;
    m_angleY = 30.0;
    m_lastTapMs = -1000000;
    update();
}

void CubeView::hideEvent(QHideEvent *event)
{
    // Leaving the page in the middle of a drag must not leave stale
    // input state behind for the next visit.
    cancelDrag();
    QWidget::hideEvent(event);
}

void CubeView::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    m_renderer.paint(painter, rect(), m_angleX, m_angleY, 0.0);
    paintHud(painter);
    ++m_frames;
}

void CubeView::paintHud(QPainter &painter)
{
    const int width = this->width();
    const int height = this->height();
    const int fontPx = qMax(13, qMin(width, height) / 28);

    QFont font = painter.font();
    font.setPixelSize(fontPx);
    painter.setFont(font);

    // Status box, top right.
    const QString status = QStringLiteral("俯仰 %1  偏航 %2  帧率 %3")
            .arg(m_angleX, 0, 'f', 1)
            .arg(m_angleY, 0, 'f', 1)
            .arg(m_fps, 0, 'f', 1);
    const QFontMetrics metrics(font);
    const int pad = 6;
    const int statusW = metrics.width(status) + 2 * pad;
    const int statusH = metrics.height() + 2 * pad;
    const QRect statusBox(width - statusW - 10, 10, statusW, statusH);
    painter.fillRect(statusBox, QColor(17, 17, 20, 220));
    painter.setPen(QColor(160, 220, 160));
    painter.drawText(statusBox, Qt::AlignCenter, status);

    // Texture source note, top left.
    if (!m_textureNote.isEmpty()) {
        const int noteW = metrics.width(m_textureNote) + 2 * pad;
        const QRect noteBox(10, 10, noteW, statusH);
        painter.fillRect(noteBox, QColor(17, 17, 20, 200));
        painter.setPen(QColor(190, 190, 190));
        painter.drawText(noteBox, Qt::AlignCenter, m_textureNote);
    }

    // Interaction hint, bottom centre.
    const QString hint =
            QStringLiteral("拖动旋转立方体     双击复位");
    const int hintW = metrics.width(hint) + 4 * pad;
    const QRect hintBox((width - hintW) / 2, height - statusH - 16,
                        hintW, statusH);
    painter.fillRect(hintBox, QColor(17, 17, 20, 200));
    painter.setPen(QColor(230, 230, 230));
    painter.drawText(hintBox, Qt::AlignCenter, hint);
}
