/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AIC_MAINWINDOW_H
#define AIC_MAINWINDOW_H

#include <QVector>
#include <QWidget>

class NavigationRail;
class StatusBar;
class QStackedWidget;
class QLabel;
class PageBase;

class MainWindow : public QWidget
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);

    void showPage(int pageId);

protected:
    void keyPressEvent(QKeyEvent *event) override;

private:
    void applyTheme();

    /* Builds the page on first use; nullptr for an unknown id. */
    PageBase *pageFor(int pageId);

    NavigationRail *m_nav = nullptr;
    StatusBar *m_status = nullptr;
    QStackedWidget *m_stack = nullptr;
    QVector<PageBase *> m_pages;
    int m_current = -1;
};

#endif // AIC_MAINWINDOW_H
