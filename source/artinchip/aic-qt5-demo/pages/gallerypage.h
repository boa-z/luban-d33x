/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AIC_GALLERYPAGE_H
#define AIC_GALLERYPAGE_H

#include <QImage>
#include <QString>
#include <QVector>
#include <QWidget>

#include "pagebase.h"

class QWidget;

class ImageTile : public QWidget
{
    Q_OBJECT

public:
    explicit ImageTile(int index, QWidget *parent = nullptr);

    void setImage(const QImage &image);

signals:
    void clicked(int index);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void enterEvent(QEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    int m_index;
    QImage m_image;
    bool m_hover = false;
    bool m_pressed = false;
};

class ImageViewer : public QWidget
{
    Q_OBJECT

public:
    explicit ImageViewer(QWidget *parent = nullptr);

    void showImage(int index);

signals:
    void closed();

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    QImage loadPhoto(int index);
    void switchPhoto(int direction);
    void startSlide(int direction, qreal from, bool fromDrag);
    void startBounceBack();
    void finishSlide();

    int m_index = 0;
    QVector<QImage> m_photos;
    qreal m_offset = 0.0;
    int m_pressX = 0;
    bool m_dragging = false;
    bool m_animating = false;
    int m_slideDirection = 0;
    QWidget *m_backButton = nullptr;
    QWidget *m_prevButton = nullptr;
    QWidget *m_nextButton = nullptr;
};

class GalleryPage : public PageBase
{
    Q_OBJECT

public:
    explicit GalleryPage(QWidget *parent = nullptr);

    QString title() const override;
    void onEnter() override;
    void onLeave() override;

    static int imageCount();
    static QString imagePath(int index);

private:
    void loadImages();
    void openViewer(int index);

    QVector<ImageTile *> m_tiles;
    ImageViewer *m_viewer = nullptr;
    bool m_loaded = false;
};

#endif // AIC_GALLERYPAGE_H
