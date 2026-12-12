/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "mainwindow.h"

#include <QApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QVariantAnimation>

#include "app/navigationrail.h"
#include "app/pagetypes.h"
#include "app/statusbar.h"
#include "pages/artvgpage.h"
#include "pages/gallerypage.h"
#include "pages/homepage.h"
#include "pages/pagebase.h"
#include "pages/settingspage.h"
#include "pages/systempage.h"
#include "pages/touchpage.h"
#include "pages/videopage.h"
#include "pages/wifipage.h"
#include "theme/thememanager.h"
#include "theme/tokens.h"

namespace {

class FadeOverlay : public QWidget
{
public:
    FadeOverlay(QWidget *parent, const QPixmap &snapshot)
        : QWidget(parent)
        , m_snapshot(snapshot)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setAttribute(Qt::WA_NoSystemBackground, true);
        setAutoFillBackground(false);
    }

    void setOpacity(qreal opacity)
    {
        m_opacity = opacity;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setOpacity(m_opacity);
        painter.drawPixmap(rect(), m_snapshot);
    }

private:
    QPixmap m_snapshot;
    qreal m_opacity = 1.0;
};

/* Touch-only surface: keyboard focus means nothing here, and the dotted
 * focus frame Qt draws inside the focused button reads as a stray grey line
 * across it -- invisible on the dark themes, plain on the light ones. */
void ignoreButtonFocus(QWidget *root)
{
    const QList<QPushButton *> buttons = root->findChildren<QPushButton *>();
    for (QPushButton *button : buttons)
        button->setFocusPolicy(Qt::NoFocus);
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QWidget(parent)
{
    setWindowFlags(Qt::FramelessWindowHint);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setAutoFillBackground(false);
    setFixedSize(1024, 600);

    QHBoxLayout *root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    m_nav = new NavigationRail(this);
    root->addWidget(m_nav);

    QWidget *content = new QWidget(this);
    content->setAttribute(Qt::WA_NoSystemBackground, true);
    content->setAutoFillBackground(false);
    QVBoxLayout *contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(0, 0, 0, 0);
    contentLayout->setSpacing(0);

    m_status = new StatusBar(content);
    contentLayout->addWidget(m_status);

    m_stack = new QStackedWidget(content);
    m_stack->setAttribute(Qt::WA_NoSystemBackground, true);
    m_stack->setAutoFillBackground(false);
    contentLayout->addWidget(m_stack, 1);
    root->addWidget(content, 1);

    /* Pages are built on first use (pageFor()) rather than all at once:
     * constructing the eight of them here measured 2.1 s on this SoC and
     * delayed the first frame, while only the home page is on screen at
     * startup.  The vector keeps the PageId order that showPage() and
     * pageFor() index by. */
    m_pages.resize(PageCount);

    connect(m_nav, &NavigationRail::pageSelected,
            this, &MainWindow::showPage);

    connect(&ThemeManager::instance(), &ThemeManager::themeChanged,
            this, &MainWindow::applyTheme);

    applyTheme();
    showPage(PageHome);

    /* ArtVgPage is the one page whose construction is genuinely heavy: it
     * decodes the affine photos and round-trips them through the aicimage
     * decoder so that the cube runs on the hardware.  Paying that on the
     * first tap would stall it, so the page is built here instead -- once
     * the event loop is running, which is after the first frame that the
     * lazy construction exists to protect. */
    QTimer::singleShot(0, this, [this]() { pageFor(PageArtVg); });
}

PageBase *MainWindow::pageFor(int pageId)
{
    PageBase *page = m_pages.at(pageId);

    if (page)
        return page;

    switch (pageId) {
    case PageHome:
        page = new HomePage(m_stack);
        connect(static_cast<HomePage *>(page), &HomePage::navigate,
                this, &MainWindow::showPage);
        break;
    case PageArtVg:
        page = new ArtVgPage(m_stack);
        break;
    case PageVideo:
        page = new VideoPage(m_stack);
        break;
    case PageGallery:
        page = new GalleryPage(m_stack);
        break;
    case PageTouch:
        page = new TouchPage(m_stack);
        break;
    case PageWifi:
        page = new WifiPage(m_stack);
        break;
    case PageSystem:
        page = new SystemPage(m_stack);
        break;
    case PageSettings:
        page = new SettingsPage(m_stack);
        break;
    default:
        return nullptr;
    }

    m_pages[pageId] = page;
    m_stack->addWidget(page);
    ignoreButtonFocus(page);

    return page;
}

void MainWindow::applyTheme()
{
    /* Applied to the pieces rather than to the application: installing a
     * sheet makes Qt re-polish every widget it reaches, which measures
     * 650 ms over the whole demo on this SoC, and all but the page on
     * screen would be invisible when it happens.  The rail and the status
     * bar are always on screen; each page wears the theme from
     * PageBase, which keeps that restyle to whichever page is showing. */
    const QString sheet = ThemeManager::instance().styleSheet();
    m_nav->setStyleSheet(sheet);
    m_status->setStyleSheet(sheet);
}

void MainWindow::showPage(int pageId)
{
    if (pageId < 0 || pageId >= m_pages.size() || pageId == m_current)
        return;

    PageBase *next = pageFor(pageId);
    if (!next)
        return;

    if (m_current >= 0) {
        PageBase *previous = m_pages.at(m_current);
        previous->onLeave();

        if (ThemeManager::instance().animationsEnabled() && isVisible()) {
            const QPixmap snapshot = previous->grab();
            const QRect geo(m_stack->mapTo(this, QPoint(0, 0)),
                            m_stack->size());
            FadeOverlay *overlay = new FadeOverlay(this, snapshot);
            overlay->setGeometry(geo);
            overlay->show();
            overlay->raise();

            QVariantAnimation *fade = new QVariantAnimation(overlay);
            fade->setStartValue(1.0);
            fade->setEndValue(0.0);
            fade->setDuration(180);
            fade->setEasingCurve(QEasingCurve::OutCubic);
            connect(fade, &QVariantAnimation::valueChanged, overlay,
                    [overlay](const QVariant &value) {
                        overlay->setOpacity(value.toReal());
                    });
            connect(fade, &QVariantAnimation::finished, overlay,
                    &QWidget::deleteLater);
            fade->start(QAbstractAnimation::DeleteWhenStopped);
        }
    }

    m_current = pageId;
    m_stack->setCurrentWidget(next);
    next->onEnter();
    m_nav->setActive(pageId);
    m_status->setTitle(next->title());
}

void MainWindow::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape || event->key() == Qt::Key_Q) {
        qApp->quit();
        return;
    }

    if (event->key() >= Qt::Key_1 && event->key() < Qt::Key_1 + PageCount) {
        showPage(event->key() - Qt::Key_1);
        return;
    }

    QWidget::keyPressEvent(event);
}
