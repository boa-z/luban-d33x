/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef QDISPLAYWINDOW_H
#define QDISPLAYWINDOW_H

#include <qpa/qplatformwindow.h>

class QDisplayWindow : public QPlatformWindow
{
public:
    explicit QDisplayWindow(QWindow *window);

    void setGeometry(const QRect &rect) override;
    void setVisible(bool visible) override;
#if QT_VERSION >= QT_VERSION_CHECK(5, 10, 0)
    void setWindowState(Qt::WindowStates state) override;
#else
    void setWindowState(Qt::WindowState state) override;
#endif
    void propagateSizeHints() override;

    WId winId() const override;

private:
#if QT_VERSION >= QT_VERSION_CHECK(5, 10, 0)
    Qt::WindowStates m_windowState;
#else
    Qt::WindowState m_windowState;
#endif
};

#endif // QDISPLAYWINDOW_H
