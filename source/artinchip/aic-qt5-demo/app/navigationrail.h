/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AIC_NAVIGATIONRAIL_H
#define AIC_NAVIGATIONRAIL_H

#include <QPixmap>
#include <QWidget>

#include "widgets/pathicon.h"

class NavigationRail : public QWidget
{
    Q_OBJECT

public:
    static constexpr int ItemCount = 7;

    explicit NavigationRail(QWidget *parent = nullptr);

    /* Both take and return a PageId rather than an item index: the
     * settings page has no rail entry, so the two no longer coincide and
     * the rail clears its highlight for pages it does not carry. */
    void setActive(int pageId);
    /* PageId of the highlighted item, or -1 while a rail-less page shows. */

signals:
    void pageSelected(int pageId);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    int indexAt(const QPoint &pos) const;
    /* Item index carrying |pageId|, or -1 when the rail has no such item. */
    static int indexOfPage(int pageId);
    QRect itemRect(int index) const;

    /* Item index, not a PageId; -1 while a rail-less page is showing. */
    int m_active = 0;
    int m_hover = -1;
    /* Brand mark, already scaled to the tile; null when the asset is
     * missing, in which case the drawn glyph stands in for it. */
    QPixmap m_brand;
};

#endif // AIC_NAVIGATIONRAIL_H
