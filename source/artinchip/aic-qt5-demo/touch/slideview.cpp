/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "slideview.h"

#include <QApplication>
#include <QDebug>
#include <QEvent>
#include <QHideEvent>
#include <QLabel>
#include <QLinearGradient>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QScroller>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include "theme/thememanager.h"
#include "theme/tokens.h"

namespace {

/* The list is a sample of a list, not the whole surface: it is inset from
 * both edges and sits in the middle of the test bench. */
constexpr int kListInset = 30;

/* One line per row, cycled: this is a scrolling test, so the rows say what
 * the gesture under test should feel like. */
const char *const kRows[] = {
    "拖动跟随手指",
    "松手后惯性滑行",
    "轻扫一下滚很远",
    "反向轻扫立即停住",
    "拖到两端有回弹",
};
constexpr int kRowCount = int(sizeof(kRows) / sizeof(kRows[0]));

constexpr int kRowHeight = 64;

/* The demo's own way with fonts (as in widgets/glasscard.cpp): the
 * application font at a pixel size.  Built once per user -- QFont is a
 * copy plus a font-engine lookup, and the delegate runs per row per frame
 * while the list is being flung. */
QFont sizedFont(int pixelSize, bool bold = false)
{
    QFont f = QApplication::font();
    f.setPixelSize(pixelSize);
    f.setBold(bold);
    return f;
}
/* The row's own number, formatted once when the item is built. */
constexpr int kNumberRole = Qt::UserRole + 1;
/* Keeps a row's own card inside the list's card, and leaves the right-hand
 * gutter the scrollbar floats in. */
constexpr qreal kRowInset = 4.0;
constexpr qreal kRowRightInset = 14.0;

/* One row is one small card: a pill with the item number in the accent,
 * then the row's text.  A stylesheet cannot colour part of an item's text,
 * and on this engine a filled rounded path only rasterizes when its brush
 * is a gradient -- hence the flat two-stop gradients throughout. */
class RowDelegate : public QStyledItemDelegate
{
public:
    explicit RowDelegate(QObject *parent)
        : QStyledItemDelegate(parent)
        , m_numberFont(sizedFont(13, true))
        , m_titleFont(sizedFont(15))
    {
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        const Aic::Palette &p = ThemeManager::instance().palette();
        const QRectF row = QRectF(option.rect).adjusted(
                    kRowInset, kRowInset, -kRowRightInset, -kRowInset);

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(Qt::NoPen);

        QLinearGradient card(row.topLeft(), row.bottomLeft());
        card.setColorAt(0.0, p.cardTop);
        card.setColorAt(1.0, p.cardBottom);
        QPainterPath cardPath;
        cardPath.addRoundedRect(row, 12.0, 12.0);
        painter->fillPath(cardPath, card);

        const QRectF pill(row.left() + 14.0, row.center().y() - 14.0,
                          42.0, 28.0);
        QColor pillColour = p.accent;
        pillColour.setAlpha(56);
        QLinearGradient pillFill(pill.topLeft(), pill.bottomLeft());
        pillFill.setColorAt(0.0, pillColour);
        pillFill.setColorAt(1.0, pillColour);
        QPainterPath pillPath;
        pillPath.addRoundedRect(pill, 14.0, 14.0);
        painter->fillPath(pillPath, pillFill);

        painter->setFont(m_numberFont);
        painter->setPen(p.accent);
        painter->drawText(pill, Qt::AlignCenter,
                          index.data(kNumberRole).toString());

        painter->setFont(m_titleFont);
        painter->setPen(p.text1);
        painter->drawText(QRectF(pill.right() + 14.0, row.top(),
                                 row.right() - pill.right() - 28.0,
                                 row.height()),
                          Qt::AlignVCenter | Qt::AlignLeft,
                          index.data(Qt::DisplayRole).toString());

        painter->restore();
    }

private:
    QFont m_numberFont;
    QFont m_titleFont;
};

} // namespace

SlideView::SlideView(QWidget *parent)
    : QWidget(parent)
{
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(kListInset, 0, kListInset, 0);
    layout->setSpacing(0);

    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("slideStatus"));
    m_status->setFixedHeight(58);
    m_status->setFont(sizedFont(15));
    m_status->setTextFormat(Qt::PlainText);
    m_status->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
    m_status->setWordWrap(true);
    // Long counters must not enlarge the page's minimum width when the
    // screen is rotated to portrait.
    m_status->setMinimumWidth(0);
    m_status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    layout->addWidget(m_status);

    m_list = new QListWidget(this);
    /* Named so the theme sheet can give this list a scroll bar that reads
     * as a progress bar: the generic one is drawn in the border colour and
     * all but disappears on the card. */
    m_list->setObjectName(QStringLiteral("slideList"));
    m_list->setFocusPolicy(Qt::NoFocus);
    m_list->setSelectionMode(QAbstractItemView::NoSelection);
    m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    m_list->setUniformItemSizes(true);
    m_list->setItemDelegate(new RowDelegate(m_list));

    for (int i = 0; i < 40; ++i) {
        QListWidgetItem *item = new QListWidgetItem(
                    QString::fromUtf8(kRows[i % kRowCount]), m_list);
        item->setData(kNumberRole,
                      QStringLiteral("%1").arg(i + 1, 2, 10, QLatin1Char('0')));
        item->setSizeHint(QSize(100, kRowHeight));
        item->setFlags(Qt::ItemIsEnabled);
    }

    layout->addWidget(m_list, 1);

    m_list->viewport()->installEventFilter(this);

    /* The status line counts the scroller's own states, which is the more
     * useful summary anyway: pressed, dragging, then the fling (Scrolling),
     * then back to rest.  The gesture events cannot be counted here: the
     * scroller's filter is installed after this one and filters run
     * last-installed-first, so it eats the phases it handles. */
    QScroller::grabGesture(m_list->viewport(), QScroller::TouchGesture);
    connect(QScroller::scroller(m_list->viewport()),
            &QScroller::stateChanged, this, [this](QScroller::State state) {
                switch (state) {
                case QScroller::Pressed:   ++m_beginCount; break;
                case QScroller::Dragging:  ++m_updateCount; break;
                case QScroller::Scrolling: ++m_endCount; break;
                case QScroller::Inactive:  ++m_cancelCount; break;
                }
                updateStatus();
            });

    connect(m_list->verticalScrollBar(), &QScrollBar::valueChanged,
            this, [this](int) { updateStatus(); });

    updateStatus();
}

void SlideView::paintEvent(QPaintEvent *)
{
    /* The list's own card, drawn under the transparent list so the rows sit
     * in a rounded panel like every other card in the demo. */
    const Aic::Palette &p = ThemeManager::instance().palette();
    const QRectF card = QRectF(m_list->geometry()).adjusted(0.5, 0.5,
                                                            -0.5, -0.5);

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(Qt::NoPen);

    QLinearGradient fill(card.topLeft(), card.bottomLeft());
    fill.setColorAt(0.0, p.bg1);
    fill.setColorAt(1.0, p.bg0);
    QPainterPath path;
    path.addRoundedRect(card, 14.0, 14.0);
    painter.fillPath(path, fill);
}

void SlideView::reset()
{
    if (QScroller::hasScroller(m_list->viewport()))
        QScroller::scroller(m_list->viewport())->stop();

    m_list->scrollToTop();
    m_list->verticalScrollBar()->setValue(0);

    m_beginCount = 0;
    m_updateCount = 0;
    m_endCount = 0;
    m_cancelCount = 0;
    m_wheelCount = 0;
    m_lastValue = 0;
    m_maxStep = 0;
    m_maxReached = 0;
    updateStatus();
}

void SlideView::updateStatus()
{
    QScrollBar *bar = m_list->verticalScrollBar();
    const int value = bar->value();
    m_maxStep = qMax(m_maxStep, qAbs(value - m_lastValue));
    m_lastValue = value;
    m_maxReached = qMax(m_maxReached, value);

    const QString phases =
            QStringLiteral("按下 %1 / 拖动 %2 / 惯性 %3 / 停止 %4")
            + QStringLiteral(" / 滚轮 %5");

    m_status->setText(
        QStringLiteral("滚动 %1 / %2 px · 单次最大 %3 px · 最远 %4 px\n"
                       "驱动 %5 · %6")
        .arg(value)
        .arg(bar->maximum())
        .arg(m_maxStep)
        .arg(m_maxReached)
        .arg(QStringLiteral("QScroller 手势"))
        .arg(phases)
        .arg(m_beginCount)
        .arg(m_updateCount)
        .arg(m_endCount)
        .arg(m_cancelCount)
        .arg(m_wheelCount));
}

void SlideView::hideEvent(QHideEvent *event)
{
    if (QScroller::hasScroller(m_list->viewport()))
        QScroller::scroller(m_list->viewport())->stop();
    QWidget::hideEvent(event);
}

bool SlideView::eventFilter(QObject *watched, QEvent *event)
{
    /* The touch phases are counted through the scroller's states; only the
     * wheel needs a look at the raw events. */
    if (watched == m_list->viewport() && event->type() == QEvent::Wheel) {
        ++m_wheelCount;
        updateStatus();
        return false;   // let the list wheel-scroll normally
    }

    return QWidget::eventFilter(watched, event);
}

