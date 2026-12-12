/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "settingspage.h"

#include <QButtonGroup>
#include <QFont>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPolygonF>
#include <QPushButton>
#include <QScrollArea>
#include <QScroller>
#include <QSysInfo>
#include <QVBoxLayout>

#include "theme/thememanager.h"
#include "theme/tokens.h"
#include "widgets/glasspanel.h"
#include "widgets/toggleswitch.h"

namespace {

QLabel *makeInfoRow(const QString &key, const QString &value, QWidget *parent)
{
    QLabel *label = new QLabel(QStringLiteral("<b>%1</b>&nbsp;&nbsp;%2")
                                   .arg(key, value), parent);
    label->setTextFormat(Qt::RichText);
    QFont f = label->font();
    f.setPixelSize(16);
    label->setFont(f);
    return label;
}

/* The closed theme selector.  It unfolds a list inside the page rather than
 * opening a popup: the display backend presents a popup window at the screen
 * origin whatever its geometry, so a QComboBox opens its list in the top-left
 * corner.
 *
 * Both the accent dot and the arrow are painted here rather than handed to
 * the button as an icon: pixmaps of one size and format come back out of the
 * display's engine cached, so an icon went on showing the colour of the
 * first theme it was made for. */
/* Where the selector paints its dot and its arrow, and the padding that
 * keeps the text clear of both.  One set of numbers: the button draws to
 * them, and the stylesheet below reserves exactly the room they take. */
constexpr qreal kDotCentre = 27.0;
constexpr qreal kDotRadius = 9.0;
constexpr qreal kArrowCentre = 26.0;   /* from the right-hand edge */
constexpr qreal kArrowHalfWidth = 6.0;
constexpr qreal kArrowHalfHeight = 3.0;
constexpr qreal kArrowTip = 4.0;
constexpr int kTextGap = 4;

class ThemeSelector : public QPushButton
{
public:
    explicit ThemeSelector(QWidget *parent)
        : QPushButton(parent)
    {
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        QPushButton::paintEvent(event);

        const Aic::Palette &p = ThemeManager::instance().palette();
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setPen(Qt::NoPen);

        /* Both sit in the padding the stylesheet leaves for them. */
        const qreal cy = height() / 2.0;
        painter.setBrush(p.accent);
        painter.drawEllipse(QPointF(kDotCentre, cy), kDotRadius, kDotRadius);

        painter.setBrush(p.text1);
        const qreal cx = width() - kArrowCentre;
        QPolygonF arrow;
        arrow << QPointF(cx - kArrowHalfWidth, cy - kArrowHalfHeight)
              << QPointF(cx + kArrowHalfWidth, cy - kArrowHalfHeight)
              << QPointF(cx, cy + kArrowTip);
        painter.drawPolygon(arrow);
    }
};

} // namespace

SettingsPage::SettingsPage(QWidget *parent)
    : PageBase(parent)
{
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(Aic::Metrics::PageMargin, Aic::Metrics::PageMargin,
                             Aic::Metrics::PageMargin, Aic::Metrics::PageMargin);
    root->setSpacing(Aic::Metrics::Gap);

    QHBoxLayout *row = new QHBoxLayout;
    row->setSpacing(Aic::Metrics::Gap);

    GlassPanel *appearance = new GlassPanel(QStringLiteral("外观"), this);
    QVBoxLayout *av = appearance->contentLayout();

    QLabel *themeLabel = new QLabel(QStringLiteral("主题"), appearance);
    /* The row labels read a size up from the controls they name. */
    QFont labelFont = themeLabel->font();
    labelFont.setPixelSize(17);
    themeLabel->setFont(labelFont);

    /* The label and its selector share a line, the way a form row reads. */
    QHBoxLayout *themeRow = new QHBoxLayout;
    themeRow->setSpacing(Aic::Metrics::Gap);
    themeRow->addWidget(themeLabel);

    m_themeButton = new ThemeSelector(appearance);
    m_themeButton->setMinimumHeight(Aic::Metrics::TouchTarget);
    /* Left-aligned name, with the room the dot and the arrow need reserved
     * from the same numbers they are drawn with.  Only the box's own text
     * alignment is set here: the colours come from the global sheet, which
     * is rebuilt per theme. */
    m_themeButton->setStyleSheet(
        QStringLiteral("text-align: left; padding-left: %1px;"
                       " padding-right: %2px;")
            .arg(int(kDotCentre + kDotRadius) + kTextGap)
            .arg(int(kArrowCentre + kArrowHalfWidth) + kTextGap));
    themeRow->addWidget(m_themeButton, 1);
    av->addLayout(themeRow);

    /* How to read the names, where each colour lands, and what the dot is,
     * said once where the picker is. */
    QLabel *themeNote = new QLabel(
        QStringLiteral("主题名读作「强调色 · 底色」：强调色用在选中的按钮、"
                       "图标和滑块上，底色是页面与卡片的大面积背景。"
                       "左侧圆点即强调色。"),
        appearance);
    themeNote->setWordWrap(true);
    QFont themeNoteFont = themeNote->font();
    themeNoteFont.setPixelSize(12);
    themeNote->setFont(themeNoteFont);
    av->addWidget(themeNote);

    /* The list the selector unfolds: ten names in one column, each a full
     * touch target.  It is a child of the panel rather than an item in its
     * layout, so it can be dropped *over* what is below the selector the
     * way a menu is, instead of shoving the panel's own rows around.  Ten
     * touch targets do not fit under the selector either, so it scrolls --
     * dragged with a finger, there being no wheel on a panel. */
    m_themeList = new QScrollArea(appearance);
    m_themeList->setFrameShape(QFrame::NoFrame);
    m_themeList->setWidgetResizable(true);
    m_themeList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_themeList->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    QWidget *listBody = new QWidget;
    listBody->setAutoFillBackground(false);
    QVBoxLayout *themeList = new QVBoxLayout(listBody);
    /* The rows sit in from the menu's own frame, so the two borders do not
     * read as one thick one. */
    themeList->setContentsMargins(18, 10, 18, 10);
    themeList->setSpacing(6);
    m_themeList->setWidget(listBody);
    /* TouchGesture, not the left-mouse-button one: this panel reports real
     * touches, and the mouse-button variant is the one for dragging with a
     * mouse. */
    QScroller::grabGesture(m_themeList->viewport(), QScroller::TouchGesture);

    m_themeGroup = new QButtonGroup(this);
    m_themeGroup->setExclusive(true);

    for (int i = 0; i < ThemeManager::themeCount(); i++) {
        const Aic::Palette &tp = ThemeManager::themePalette(i);
        QPushButton *button = new QPushButton(ThemeManager::themeName(i),
                                              listBody);
        button->setCheckable(true);
        button->setMinimumHeight(Aic::Metrics::TouchTarget);
        /* Each entry wears its own accent and ink, so the open list can be
         * read without trying the themes one at a time. */
        button->setStyleSheet(
            QStringLiteral("QPushButton { border-color: %1; text-align: left;"
                           " padding-left: 18px; }"
                           "QPushButton:checked { background: %1; color: %2;"
                           " border-color: %1; }")
                .arg(tp.accent.name(), tp.ink.name()));
        m_themeGroup->addButton(button, i);
        themeList->addWidget(button);
    }
    themeList->addStretch();

    /* A step away from the theme block: the two settings are unrelated, and
     * the note above belongs to the first one. */
    av->addSpacing(18);

    /* Same form row as the theme above: label on the left, control on the
     * same line, starting where the selector does. */
    QHBoxLayout *animRow = new QHBoxLayout;
    animRow->setSpacing(Aic::Metrics::Gap);
    QLabel *animLabel = new QLabel(QStringLiteral("动效"), appearance);
    animLabel->setFont(labelFont);
    animRow->addWidget(animLabel);

    m_animSwitch = new ToggleSwitch(appearance);
    animRow->addWidget(m_animSwitch);
    animRow->addStretch();
    av->addLayout(animRow);

    QLabel *note = new QLabel(
        QStringLiteral("提示：关闭动效可降低 CPU 占用，适合长时间展示。"),
        appearance);
    note->setWordWrap(true);
    QFont noteFont = note->font();
    noteFont.setPixelSize(12);
    note->setFont(noteFont);
    av->addWidget(note);
    av->addStretch();

    GlassPanel *about = new GlassPanel(QStringLiteral("关于"), this);
    QVBoxLayout *bv = about->contentLayout();
    bv->addWidget(makeInfoRow(QStringLiteral("芯片"),
                              QStringLiteral("ArtInChip AIC1611"), about));
    bv->addWidget(makeInfoRow(QStringLiteral("CPU"),
                              QStringLiteral("C907 x2 + E907 RTSS"), about));
    bv->addWidget(makeInfoRow(QStringLiteral("Qt"),
                              QString::fromLatin1(qVersion()), about));
    bv->addWidget(makeInfoRow(QStringLiteral("平台"),
                              QGuiApplication::platformName(), about));
    bv->addWidget(makeInfoRow(QStringLiteral("内核"),
                              QSysInfo::kernelVersion(), about));
    bv->addWidget(makeInfoRow(QStringLiteral("图形"),
                              QStringLiteral("ArtVG 2.5D / DE 2.0"), about));
    bv->addStretch();

    row->addWidget(appearance, 1);
    row->addWidget(about, 1);
    root->addLayout(row);

    connect(m_themeButton, &QPushButton::clicked, this, [this]() {
        setThemeListOpen(!m_themeList->isVisible());
    });
    connect(m_themeGroup, QOverload<int>::of(&QButtonGroup::buttonClicked),
            this, [this](int id) {
        ThemeManager::instance().setTheme(ThemeManager::Theme(id));
        setThemeListOpen(false);
    });
    connect(m_animSwitch, &ToggleSwitch::toggled, this, [](bool on) {
        ThemeManager::instance().setAnimationsEnabled(on);
    });
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged,
            this, &SettingsPage::syncButtons);
    connect(&ThemeManager::instance(), &ThemeManager::animationsChanged,
            this, &SettingsPage::syncButtons);

    setThemeListOpen(false);
    syncButtons();
}

void SettingsPage::styleThemeList()
{
    /* The list wears a frame of its own: it is a menu lying over the panel,
     * and without one it reads as part of the panel it is covering.  Only
     * the theme moves these colours -- a new sheet re-polishes the whole
     * subtree, so it is not rebuilt when the animations switch flips. */
    const Aic::Palette &p = ThemeManager::instance().palette();
    m_themeList->setStyleSheet(
        QStringLiteral("QScrollArea { background: %1; border: 1px solid %2;"
                       " border-radius: 12px; }"
                       "QScrollArea > QWidget { background: transparent; }"
                       "QScrollArea > QWidget > QWidget"
                       " { background: transparent; }")
            .arg(p.cardHover.name(QColor::HexArgb),
                 p.border.name(QColor::HexArgb)));
}

void SettingsPage::setThemeListOpen(bool open)
{
    if (!open) {
        m_themeList->hide();
        return;
    }

    /* Hung under the selector, as wide as it is, and never past the panel's
     * own card: the rest of the list is a drag away. */
    const QRect box = m_themeButton->geometry();
    const int top = box.bottom() + 1 + 4;
    const int room = m_themeButton->parentWidget()->height() - top - 16;
    const int wanted = m_themeList->widget()->sizeHint().height();
    m_themeList->setGeometry(box.left(), top, box.width(),
                             qBound(120, wanted, room));
    m_themeList->raise();
    m_themeList->show();
}

QString SettingsPage::title() const
{
    return QStringLiteral("设置");
}

void SettingsPage::onEnter()
{
    syncButtons();
}

void SettingsPage::syncButtons()
{
    const ThemeManager &theme = ThemeManager::instance();

    styleThemeList();

    m_themeButton->setText(ThemeManager::themeName(theme.theme()));

    if (QAbstractButton *current = m_themeGroup->button(int(theme.theme())))
        current->setChecked(true);

    m_animSwitch->setChecked(theme.animationsEnabled());
}
