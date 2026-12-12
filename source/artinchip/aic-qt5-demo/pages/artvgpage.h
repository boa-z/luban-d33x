/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AIC_ARTVGPAGE_H
#define AIC_ARTVGPAGE_H

#include <QElapsedTimer>
#include <QImage>
#include <QPixmap>
#include <QQuaternion>
#include <QTimer>
#include <QVector>
#include <QWidget>

#include "pagebase.h"

class QLabel;
class QPushButton;

class ArtCanvas : public QWidget
{
    Q_OBJECT

public:
    enum Mode {
        PathGradient = 0,
        Affine,
        Cube,
    };

    explicit ArtCanvas(QWidget *parent = nullptr);

    void setMode(Mode mode);
    void setRunning(bool running);

signals:
    void fpsUpdated(int fps);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void tick();
    void rebuildBackground();
    void rebuildSpaceBackground();
    void drawPathGradient(QPainter &p);
    void drawAffine(QPainter &p);
    void drawCube(QPainter &p);
    QImage makeTexture(int hue) const;

    QTimer m_timer;
    Mode m_mode = PathGradient;
    qreal m_phase = 0.0;
    QElapsedTimer m_fpsTimer;
    int m_frames = 0;
    QImage m_texture;
    QImage m_background;
    QImage m_spaceBackground;
    QQuaternion m_cubeRotation;
    QVector<QImage> m_faces;
    QVector<QImage> m_photos;
    QVector<QImage> m_thumbs;
    QVector<QImage> m_planets;
    QVector<QString> m_photoDecode;
    QVector<QSize> m_photoSizes;
};

class ArtVgPage : public PageBase
{
    Q_OBJECT

public:
    explicit ArtVgPage(QWidget *parent = nullptr);

    QString title() const override;
    void onEnter() override;
    void onLeave() override;

private:
    void setMode(int mode);

    ArtCanvas *m_canvas = nullptr;
    QLabel *m_description = nullptr;
    QLabel *m_fps = nullptr;
    QVector<QPushButton *> m_buttons;
};

#endif // AIC_ARTVGPAGE_H
