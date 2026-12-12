/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AIC_PAGEBASE_H
#define AIC_PAGEBASE_H

#include <QWidget>

class PageBase : public QWidget
{
    Q_OBJECT

public:
    explicit PageBase(QWidget *parent = nullptr);

    virtual QString title() const = 0;
    virtual void onEnter() {}
    virtual void onLeave() {}

protected:
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;

    /* Paints the shared aurora background. */
    void paintBackground(QPainter &painter);

    /* Clears the page to transparent before painting; video pages rely
     * on this to punch a hole through the window into the video layer. */

    /* Full-page rectangle for the mpp_disp video layer: its width must be
     * 16-pixel aligned. */
    QRect alignedPageRect() const
    {
        QRect r = rect();
        r.setWidth(r.width() & ~15);
        return r;
    }

    /* The same rectangle in window coordinates, as the decoder expects. */
    QRect globalAlignedRect() const
    {
        const QRect local = alignedPageRect();
        return QRect(local.topLeft() + mapTo(window(), QPoint(0, 0)),
                     local.size());
    }

private:
    /* Set when the theme changed while this page was not showing. */
    bool m_styleStale = false;
};

#endif // AIC_PAGEBASE_H
