/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#include "qdisplaywindow.h"
#include "qdisplaydebug.h"
#include <QtGui/qpa/qwindowsysteminterface.h>
#include <QtGui/qpa/qplatformscreen.h>
#include <QDebug>

QDisplayWindow::QDisplayWindow(QWindow *window)
    : QPlatformWindow(window)
    , m_windowState(Qt::WindowNoState)
{
}

void QDisplayWindow::setGeometry(const QRect &rect)
{
    QRect clamped = rect;
    QSize screenSize = screen()->geometry().size();

    if (clamped.width() > screenSize.width() || clamped.height() > screenSize.height())
        clamped.setSize(screenSize);

    qInfo("QDisplayWindow: setGeometry req=%d,%d %dx%d -> %d,%d %dx%d screen=%dx%d",
          rect.x(), rect.y(), rect.width(), rect.height(),
          clamped.x(), clamped.y(), clamped.width(), clamped.height(),
          screenSize.width(), screenSize.height());

    // Same order as Qt's QFbWindow: announce the new geometry first,
    // then store the platform geometry.
    QWindowSystemInterface::handleGeometryChange(window(), clamped);
    QPlatformWindow::setGeometry(clamped);
}

void QDisplayWindow::setVisible(bool visible)
{
   if (visible) {
       if (m_windowState & Qt::WindowFullScreen)
           setGeometry(screen()->geometry());
       else if (m_windowState & Qt::WindowMaximized)
           setGeometry(screen()->availableGeometry());
   }

   qInfo("QDisplayWindow: setVisible=%d state=0x%x screen=%dx%d geometry=%dx%d",
         visible, int(m_windowState),
         screen()->geometry().width(), screen()->geometry().height(),
         geometry().width(), geometry().height());

    QPlatformWindow::setVisible(visible);
    if (visible)
        QWindowSystemInterface::handleExposeEvent(window(), QRegion(geometry()));
}

#if QT_VERSION >= QT_VERSION_CHECK(5, 10, 0)
void QDisplayWindow::setWindowState(Qt::WindowStates state)
#else
void QDisplayWindow::setWindowState(Qt::WindowState state)
#endif
{
    QPlatformWindow::setWindowState(state);
    m_windowState = state;

    if (!screen())
        return;

    const Qt::WindowStates states = state;
    if (states & Qt::WindowFullScreen) {
        const QRect target = screen()->geometry();
        if (geometry() != target)
            setGeometry(target);
    } else if (states & Qt::WindowMaximized) {
        const QRect target = screen()->availableGeometry();
        if (geometry() != target)
            setGeometry(target);
    }
}

void QDisplayWindow::propagateSizeHints()
{
    QSize screenSize = screen()->geometry().size();
    window()->setMaximumSize(screenSize);
}

WId QDisplayWindow::winId() const
{
    return WId(this);
}
