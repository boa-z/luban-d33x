/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef TESTSPAGE_H
#define TESTSPAGE_H

#include <QWidget>
#include <QImage>
#include <QStringList>

class ImageCache;
class ImageLabel;
class ScaleLabel;
class RotateLabel;
class PathLabel;
class GradientLabel;
class QLabel;
class QTimer;

// The original test layout: a row of widgets, each one exercising a
// different paint path, over the colour-bar background. The page owns
// what makes it move -- the slide show, the two rotating widgets and
// their timers -- so the window only has to steer it.
class TestsPage : public QWidget
{
    Q_OBJECT
public:
    // |cache| is shared with the cube page (one byte budget for the whole
    // app), and must outlive this page.
    explicit TestsPage(ImageCache &cache, QWidget *parent = nullptr);

    // Loads the slide show images and starts the animations. Called once,
    // before the first paint.
    void loadImages();

    // Image navigation, driven by the window's keys and mouse clicks.
    bool hasImages() const { return !m_imagePaths.isEmpty(); }
    void nextImage();
    void prevImage();

    // The animations run only while the page is on screen: a hidden page
    // does not repaint, so decoding ahead of it would only add another
    // page's work to the frame.
    void setActive(bool active);

protected:
    void paintEvent(QPaintEvent *ev) override;

private:
    void updateInfo();
    void scanImages();
    void displayCurrentImage();

    ImageCache &m_cache;
    QLabel *m_infoLabel;
    ImageLabel *m_imageLabel;
    QLabel *m_pixmapLabel;
    RotateLabel *m_rotateTopRight;
    ScaleLabel *m_scaleLabel50;
    RotateLabel *m_rotateBottomRight;
    PathLabel *m_pathLabel;
    GradientLabel *m_gradientLabel;
    QLabel *m_decodeLabel;
    QLabel *m_colorLabel;
    QLabel *m_roundedLabel;

    QStringList m_imagePaths;
    int m_currentIndex = -1;
    QImage m_rotateImgTop;
    QImage m_rotateImgBottom;
    qreal m_rotateAngle = 0.0;
    QTimer *m_slideTimer;
    QTimer *m_rotTimer;
};

#endif // TESTSPAGE_H
