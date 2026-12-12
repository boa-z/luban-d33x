/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "touchpage.h"

#include <QButtonGroup>
#include <QDir>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainterPath>
#include <QPushButton>
#include <QRegion>
#include <QStackedWidget>
#include <QTimer>
#include <QTouchEvent>
#include <QVBoxLayout>

#include "touch/cubeview.h"
#include "touch/multipointerview.h"
#include "touch/singlepointerview.h"
#include "touch/slideview.h"
#include "touch/zoomview.h"
#include "theme/thememanager.h"
#include "theme/tokens.h"
#include "widgets/glasspanel.h"

namespace {

/* Order of the stacked surfaces, which is also the order of the panel
 * buttons and of kDescriptions. */
enum Surface {
    SurfaceSingle = 0,
    SurfaceMulti,
    SurfaceSlide,
    SurfaceZoom,
    SurfaceCube,
};

const char *const kLabels[] = {
    "单指轨迹", "多指轨迹", "列表滑动", "双指缩放", "2.5D 立方体",
};

/* Kept to about three wrapped lines each: the panel is 200 x 422 px and
 * the five mode buttons already take more than half of it. */
const char *const kDescriptions[] = {
    "跟踪单个触点的轨迹、速度与压力。",
    "多指同时画轨迹并逐点标注；触点由 aicdisplay evdev MT-B 解码。",
    "QScroller 触摸手势驱动 QListWidget 惯性滚动。",
    "双指捏合缩放与平移，卡片按新变换位块拷贝。",
    "手指拖拽旋转，松手带惯性；透视贴图 + 逐面光照，与图形页同一个立方体。",
};

constexpr int kSurfaceCount =
        int(sizeof(kLabels) / sizeof(kLabels[0]));

QString mediaDir()
{
    const QByteArray env = qgetenv("AIC_QT5_DEMO_DIR");
    return env.isEmpty()
        ? QStringLiteral("/usr/local/aic-qt5-demo/media")
        : QString::fromLocal8Bit(env) + QStringLiteral("/media");
}

} // namespace

TouchPage::TouchPage(QWidget *parent)
    : PageBase(parent)
{
    const Aic::Palette &p = ThemeManager::instance().palette();

    QHBoxLayout *root = new QHBoxLayout(this);
    root->setContentsMargins(Aic::Metrics::PageMargin, Aic::Metrics::PageMargin,
                             Aic::Metrics::PageMargin, Aic::Metrics::PageMargin);
    root->setSpacing(Aic::Metrics::Gap);

    m_stack = new QStackedWidget(this);
    m_stack->setAttribute(Qt::WA_NoSystemBackground, true);
    m_stack->setAutoFillBackground(false);
    root->addWidget(m_stack, 1);

    m_single = new SinglePointerView(m_stack);
    m_multi = new MultiPointerView(m_stack);
    m_slide = new SlideView(m_stack);
    m_zoom = new ZoomView(m_stack);
    m_cube = new CubeView(m_stack);

    m_stack->addWidget(m_single);
    m_stack->addWidget(m_multi);
    m_stack->addWidget(m_slide);
    m_stack->addWidget(m_zoom);
    m_stack->addWidget(m_cube);

    /* The panel readout observes the touch stream instead of the views
     * reporting into it: the filter returns false and never consumes an
     * event, so the surfaces keep owning their touches untouched. */
    for (int i = 0; i < kSurfaceCount; i++) {
        QWidget *surface = m_stack->widget(i);
        surface->installEventFilter(this);
        const QList<QWidget *> children = surface->findChildren<QWidget *>();
        for (QWidget *child : children)
            child->installEventFilter(this);
    }

    GlassPanel *side = new GlassPanel(QStringLiteral("触摸测试"), this);
    side->setFixedWidth(200);
    QVBoxLayout *sv = side->contentLayout();

    /* Readout on one line: the panel is only 200 px wide and five mode
     * buttons plus a description already fill its height. */
    QHBoxLayout *readout = new QHBoxLayout;
    readout->setContentsMargins(0, 0, 0, 0);
    readout->setSpacing(6);

    m_contacts = new QLabel(QStringLiteral("0"), side);
    QFont contactsFont = m_contacts->font();
    contactsFont.setPixelSize(28);
    contactsFont.setWeight(QFont::Bold);
    m_contacts->setFont(contactsFont);
    m_contacts->setStyleSheet(QStringLiteral("color:%1;").arg(p.accent.name()));
    readout->addWidget(m_contacts, 0, Qt::AlignBottom);

    QLabel *caption = new QLabel(QStringLiteral("个触点"), side);
    QFont captionFont = caption->font();
    captionFont.setPixelSize(13);
    caption->setFont(captionFont);
    caption->setStyleSheet(QStringLiteral("color:%1;").arg(p.text3.name()));
    readout->addWidget(caption, 0, Qt::AlignBottom);
    readout->addStretch();

    m_rate = new QLabel(QStringLiteral("上报 0 Hz"), side);
    QFont rateFont = m_rate->font();
    rateFont.setPixelSize(12);
    m_rate->setFont(rateFont);
    m_rate->setStyleSheet(QStringLiteral("color:%1;").arg(p.text2.name()));
    readout->addWidget(m_rate, 0, Qt::AlignBottom);

    sv->addLayout(readout);
    sv->addSpacing(4);

    QVBoxLayout *modes = new QVBoxLayout;
    modes->setContentsMargins(0, 0, 0, 0);
    modes->setSpacing(6);

    QButtonGroup *group = new QButtonGroup(this);
    group->setExclusive(true);

    for (int i = 0; i < kSurfaceCount; i++) {
        QPushButton *button = new QPushButton(QString::fromUtf8(kLabels[i]),
                                              side);
        button->setCheckable(true);
        button->setMinimumHeight(42);
        group->addButton(button, i);
        modes->addWidget(button);
        m_buttons.append(button);
    }
    m_buttons.first()->setChecked(true);
    sv->addLayout(modes);
    sv->addSpacing(4);

    m_description = new QLabel(QString::fromUtf8(kDescriptions[SurfaceSingle]),
                               side);
    m_description->setWordWrap(true);
    QFont descFont = m_description->font();
    descFont.setPixelSize(13);
    m_description->setFont(descFont);
    sv->addWidget(m_description);

    sv->addStretch();

    QPushButton *reset = new QPushButton(QStringLiteral("清屏"), side);
    reset->setMinimumHeight(42);
    sv->addWidget(reset);

    connect(group, QOverload<int>::of(&QButtonGroup::buttonClicked),
            this, &TouchPage::setSurface);
    connect(reset, &QPushButton::clicked, this, &TouchPage::resetSurface);

    m_rateTimer.setInterval(500);
    connect(&m_rateTimer, &QTimer::timeout, this, &TouchPage::updateRate);

    connect(&ThemeManager::instance(), &ThemeManager::themeChanged,
            this, [this, side, caption]() {
                const Aic::Palette &pal = ThemeManager::instance().palette();
                m_contacts->setStyleSheet(QStringLiteral("color:%1;")
                                              .arg(pal.accent.name()));
                m_rate->setStyleSheet(QStringLiteral("color:%1;")
                                          .arg(pal.text2.name()));
                caption->setStyleSheet(QStringLiteral("color:%1;")
                                           .arg(pal.text3.name()));
                side->update();
            });

    root->addWidget(side);
}

QString TouchPage::title() const
{
    return QStringLiteral("触摸测试台");
}

void TouchPage::onEnter()
{
    /* aic_touch_suite opens every task with a clean surface and calls the
     * same reset from its header button. */
    resetSurface();
    m_clock.start();
    m_rateTimer.start();
}

void TouchPage::onLeave()
{
    m_rateTimer.stop();
    clearReadout();
}

void TouchPage::setSurface(int index)
{
    if (index < 0 || index >= kSurfaceCount)
        return;

    m_stack->setCurrentIndex(index);

    /* Six decoded PNGs cost six DMA-BUF allocations through aicimage, so
     * the cube textures wait until the cube surface is actually opened.
     * They are what the graphics lab's paintFaceTexture() bakes at
     * startup, shipped as assets so this page does not depend on that
     * page having run first. */
    if (index == SurfaceCube && !m_cubeLoaded) {
        m_cubeLoaded = true;
        m_cube->loadTextures(QDir(mediaDir()).filePath(QStringLiteral("touch")));
    }

    m_description->setText(QString::fromUtf8(kDescriptions[index]));
}

void TouchPage::resetSurface()
{
    switch (m_stack->currentIndex()) {
    case SurfaceSingle:
        m_single->reset();
        break;
    case SurfaceMulti:
        m_multi->reset();
        break;
    case SurfaceSlide:
        m_slide->reset();
        break;
    case SurfaceZoom:
        m_zoom->reset();
        break;
    case SurfaceCube:
        m_cube->resetView();
        break;
    default:
        break;
    }

    m_events = 0;
    clearReadout();
}

void TouchPage::clearReadout()
{
    m_contacts->setText(QStringLiteral("0"));
    m_rate->setText(QStringLiteral("上报 0 Hz"));
}

bool TouchPage::isSurface(const QObject *object) const
{
    return object == m_single || object == m_multi || object == m_slide
        || object == m_zoom || object == m_cube;
}

void TouchPage::applyMask(QWidget *surface)
{
    /* The surfaces fill their whole rectangle with an opaque scene, so
     * the corners have to be cut away for the page background to show
     * through. */
    QPainterPath corners;
    corners.addRoundedRect(QRectF(surface->rect()),
                           Aic::Metrics::CardRadius,
                           Aic::Metrics::CardRadius);
    surface->setMask(QRegion(corners.toFillPolygon().toPolygon()));
}

bool TouchPage::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type()) {
    case QEvent::Resize:
        /* Masking in resizeEvent() would race the layout: the surfaces
         * still carry their previous geometry when the page is resized. */
        if (isSurface(watched))
            applyMask(static_cast<QWidget *>(watched));
        break;
    case QEvent::TouchBegin:
    case QEvent::TouchUpdate:
    case QEvent::TouchEnd:
    case QEvent::TouchCancel:
        /* Only the widgets that declared themselves touch receivers are
         * counted; an ignored event would otherwise be seen again as it
         * propagates up the parent chain. */
        if (watched->isWidgetType()
            && static_cast<QWidget *>(watched)
                   ->testAttribute(Qt::WA_AcceptTouchEvents)) {
            noteTouchEvent(static_cast<QTouchEvent *>(event));
        }
        break;
    default:
        break;
    }

    return PageBase::eventFilter(watched, event);
}

void TouchPage::noteTouchEvent(QTouchEvent *event)
{
    int contacts = 0;
    const QList<QTouchEvent::TouchPoint> &points = event->touchPoints();
    for (const QTouchEvent::TouchPoint &point : points) {
        if (point.state() != Qt::TouchPointReleased)
            contacts++;
    }

    const QString text = QString::number(contacts);
    if (m_contacts->text() != text)
        m_contacts->setText(text);

    m_events++;
}

void TouchPage::updateRate()
{
    const qint64 span = m_clock.nsecsElapsed();
    const int hz = span > 0
        ? static_cast<int>((m_events * 1000000000LL + span / 2) / span)
        : 0;

    m_events = 0;
    m_clock.restart();

    const QString text = QStringLiteral("上报 %1 Hz").arg(hz);
    if (m_rate->text() != text)
        m_rate->setText(text);
}
