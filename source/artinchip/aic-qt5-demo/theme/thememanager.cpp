/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "thememanager.h"

#include <QSettings>

namespace {

/* "#RRGGBB" or "#RRGGBBAA", the CSS order, so a value can be pasted
 * straight out of the mock-ups.  Note that this is not the #AARRGGBB that
 * QColor::name(HexArgb) writes.  Parsed here rather than left to
 * QColor::setNamedColor, whose alpha form has moved around between Qt
 * versions, and because a typo has to be obvious instead of silently
 * turning into black. */
QColor fromHex(const char *text)
{
    QString s = QString::fromLatin1(text).trimmed();
    if (s.startsWith(QLatin1Char('#')))
        s.remove(0, 1);

    bool ok = false;
    const uint v = s.toUInt(&ok, 16);
    if (!ok || (s.size() != 6 && s.size() != 8)) {
        qWarning("theme colour '%s' is not #RRGGBB or #RRGGBBAA", text);
        return QColor(0xFF, 0x00, 0xFF);
    }

    if (s.size() == 8)
        return QColor(int((v >> 24) & 0xFF), int((v >> 16) & 0xFF),
                      int((v >> 8) & 0xFF), int(v & 0xFF));

    return QColor(int((v >> 16) & 0xFF), int((v >> 8) & 0xFF), int(v & 0xFF));
}

/* Argument order, kept in step with the table below:
 *    0 bg0        1 bg1        2 bg2        3 card      4 cardHover
 *    5 cardTop    6 cardBottom 7 border     8 text1     9 text2
 *   10 text3     11 accent    12 accent2   13 success  14 warning
 *   15 danger    16 ink */
Aic::Palette pal(const char *bg0, const char *bg1, const char *bg2,
                 const char *card, const char *cardHover, const char *cardTop,
                 const char *cardBottom, const char *border, const char *text1,
                 const char *text2, const char *text3, const char *accent,
                 const char *accent2, const char *success, const char *warning,
                 const char *danger, const char *ink)
{
    Aic::Palette p;
    p.bg0 = fromHex(bg0);
    p.bg1 = fromHex(bg1);
    p.bg2 = fromHex(bg2);
    p.card = fromHex(card);
    p.cardHover = fromHex(cardHover);
    p.cardTop = fromHex(cardTop);
    p.cardBottom = fromHex(cardBottom);
    p.border = fromHex(border);
    p.text1 = fromHex(text1);
    p.text2 = fromHex(text2);
    p.text3 = fromHex(text3);
    p.accent = fromHex(accent);
    p.accent2 = fromHex(accent2);
    p.success = fromHex(success);
    p.warning = fromHex(warning);
    p.danger = fromHex(danger);
    p.ink = fromHex(ink);
    return p;
}

struct ThemeDef {
    const char *name;
    /* Light surfaces: the page halos and the media scrims mix against it. */
    bool dark;
    Aic::Palette palette;
};

/* One palette per theme.  The accents are deliberately spread over the hue
 * circle, and each surface carries a trace of its accent so a page reads as
 * one cast rather than a coloured button on neutral grey.  Contrast has been
 * checked per theme: body text stays above 5:1 on its card, and `ink` is the
 * near-black or white that wins against that theme's accent.
 *
 * Every name reads "<accent> · <surface>", the two things that tell one
 * theme from another -- three of them share 靛紫 and differ in the surface
 * alone, and the two light ones share the same near-white card. */
const ThemeDef *themeTable()
{
    static const ThemeDef table[ThemeManager::ThemeCount] = {
        { "靛紫 · 深蓝黑", true, pal(
            /* bg0 */      "#151C2C", /* bg1 */ "#1B2438", /* bg2 */ "#111827",
            /* card */     "#202A40", /* hover */ "#2A3650",
            /* cardTop */  "#26324A", /* bottom */ "#1B2438",
            /* border */   "#FFFFFF28",
            /* text1 */    "#F5F7FA", /* text2 */ "#A8B3C7", /* text3 */ "#6B7A93",
            /* accent */   "#8B5CF6", /* accent2 */ "#22D3EE",
            /* success */  "#34D399", /* warning */ "#FBBF24",
            /* danger */   "#FB7185", /* ink */ "#08111C") },

        { "靛蓝 · 海军蓝", true, pal(
            "#141B33", "#1A2342", "#10162B",
            "#212B4E", "#2C3862", "#283456", "#1D2640", "#FFFFFF29",
            "#F4F6FC", "#ABB6D4", "#7481A6",
            "#818CF8", "#38BDF8",
            "#34D399", "#FBBF24", "#FB7185", "#08111C") },

        { "天青 · 青灰", true, pal(
            "#12202B", "#182B39", "#0D1821",
            "#1E3546", "#294557", "#243A4A", "#182834", "#FFFFFF29",
            "#F2F8FB", "#A4B9C8", "#6E8697",
            "#0EA5E9", "#6366F1",
            "#34D399", "#FBBF24", "#FB7185", "#08111C") },

        { "品红 · 夜紫", true, pal(
            "#211527", "#2B1C34", "#1A0F1F",
            "#372342", "#452D54", "#3E284A", "#2E1D37", "#FFFFFF2E",
            "#FCF4FD", "#C7B0D0", "#927C9D",
            "#D946EF", "#22D3EE",
            "#34D399", "#FBBF24", "#FB7185", "#08111C") },

        { "松石 · 墨绿", true, pal(
            "#0F1F1D", "#142A27", "#0A1715",
            "#1C3733", "#264741", "#203E39", "#152A27", "#FFFFFF29",
            "#F1FAF8", "#A2C2BC", "#6C8D87",
            "#2DD4BF", "#38BDF8",
            "#34D399", "#FBBF24", "#FB7185", "#08111C") },

        { "靛紫 · 暖棕", true, pal(
            "#292320", "#332C27", "#201B18",
            "#3E3630", "#4A413A", "#403831", "#302A25", "#FFFFFF29",
            "#FBF7F3", "#C6BBB1", "#948A80",
            "#8B5CF6", "#22D3EE",
            "#34D399", "#FBBF24", "#FB7185", "#08111C") },

        { "靛紫 · 石墨灰", true, pal(
            "#22262C", "#2A2F37", "#1B1F24",
            "#343A44", "#404752", "#383E48", "#2A2F37", "#FFFFFF29",
            "#F6F7F9", "#B4BBC6", "#868E9B",
            "#8B5CF6", "#22D3EE",
            "#34D399", "#FBBF24", "#FB7185", "#08111C") },

        { "靛紫 · 雾蓝", true, pal(
            "#1E2A44", "#27354F", "#182238",
            "#31405E", "#3D4E70", "#344464", "#263450", "#FFFFFF2B",
            "#F5F8FC", "#AFBDD4", "#7E8CA6",
            "#8B5CF6", "#22D3EE",
            "#34D399", "#FBBF24", "#FB7185", "#08111C") },

        { "紫罗兰 · 米色", false, pal(
            "#F4F1EB", "#FBF9F5", "#ECE7DE",
            "#FFFFFF", "#F6F3EE", "#FFFFFF", "#F6F3EE", "#2920141F",
            "#1B1712", "#524C3E", "#8B8371",
            "#7C3AED", "#0EA5E9",
            "#10B981", "#F59E0B", "#EF4444", "#FFFFFF") },

        { "天青 · 冷白", false, pal(
            "#EEF2F8", "#F8FAFD", "#E6ECF6",
            "#FFFFFF", "#F4F7FC", "#FFFFFF", "#F0F4FA", "#1018281E",
            "#101828", "#475467", "#98A2B3",
            "#0EA5E9", "#7C3AED",
            "#10B981", "#F59E0B", "#EF4444", "#08111C") },
    };

    return table;
}

} // namespace

ThemeManager &ThemeManager::instance()
{
    static ThemeManager manager;
    return manager;
}

ThemeManager::ThemeManager()
{
    QSettings settings(QStringLiteral("ArtInChip"), QStringLiteral("aic-qt5-demo"));
    const int stored = settings.value(QStringLiteral("theme"),
                                      int(DefaultTheme)).toInt();
    m_theme = (stored >= 0 && stored < ThemeCount) ? Theme(stored) : DefaultTheme;

    /* AIC_QT5_DEMO_THEME=<id> pins the theme for a capture run without
     * disturbing the stored choice. */
    bool forced = false;
    const int id = qEnvironmentVariableIntValue("AIC_QT5_DEMO_THEME", &forced);
    if (forced && id >= 0 && id < ThemeCount)
        m_theme = Theme(id);

    m_animations = settings.value(QStringLiteral("animations"), true).toBool();
    rebuildPalette();
}

void ThemeManager::rebuildPalette()
{
    m_palette = themeTable()[m_theme].palette;
}

bool ThemeManager::isDark() const
{
    return themeTable()[m_theme].dark;
}

QString ThemeManager::themeName(int id)
{
    if (id < 0 || id >= ThemeCount)
        return QString();

    return QString::fromUtf8(themeTable()[id].name);
}

const Aic::Palette &ThemeManager::themePalette(int id)
{
    if (id < 0 || id >= ThemeCount)
        id = Dark;

    return themeTable()[id].palette;
}

void ThemeManager::setTheme(Theme theme)
{
    if (theme < 0 || theme >= ThemeCount || m_theme == theme)
        return;

    m_theme = theme;
    rebuildPalette();
    QSettings settings(QStringLiteral("ArtInChip"), QStringLiteral("aic-qt5-demo"));
    settings.setValue(QStringLiteral("theme"), int(theme));
    emit themeChanged();
}

void ThemeManager::setAnimationsEnabled(bool enabled)
{
    if (m_animations == enabled)
        return;

    m_animations = enabled;
    QSettings settings(QStringLiteral("ArtInChip"), QStringLiteral("aic-qt5-demo"));
    settings.setValue(QStringLiteral("animations"), enabled);
    emit animationsChanged(enabled);
}

QString ThemeManager::styleSheet() const
{
    const Aic::Palette &p = m_palette;
    const QString card = p.card.name(QColor::HexArgb);
    const QString hover = p.cardHover.name(QColor::HexArgb);
    const QString border = p.border.name(QColor::HexArgb);
    const QString text1 = p.text1.name();
    const QString accent = p.accent.name();
    const QString accent2 = p.accent2.name();
    const QString ink = p.ink.name();
    const QString text3 = p.text3.name();

    return QString(
        "QPushButton {"
        "  background: %1; color: %2; border: 1px solid %3;"
        "  border-radius: 12px; padding: 9px 18px; font-size: 15px;"
        "}"
        "QPushButton:hover { background: %4; }"
        "QPushButton:pressed { background: %4; }"
        "QPushButton:checked {"
        "  background: %5; color: %7; border-color: %5;"
        "  font-weight: 600;"
        "}"
        "QPushButton#accentButton {"
        "  background: %5; color: %7; border: none; font-weight: 600;"
        "}"
        "QPushButton#accentButton:hover { background: %6; color: %7; }"
        "QSlider::groove:horizontal {"
        "  height: 6px; background: %3; border-radius: 3px;"
        "}"
        "QSlider::sub-page:horizontal {"
        "  background: %5; border-radius: 3px;"
        "}"
        "QSlider::handle:horizontal {"
        "  width: 18px; height: 18px; margin: -7px 0;"
        "  border-radius: 9px; background: %2;"
        "}"
        "QLabel { color: %2; }"
        /* The touch bench's list.  Its rows are painted by the view's own
         * delegate, so all that is styled here is the list's chrome and
         * its status line. */
        "QLabel#slideStatus { color: %8; font-size: 13px; }"
        "QListWidget { background: transparent; border: none; outline: none; }"
        "QListWidget > QWidget { background: transparent; }"
        /* The touch bench's scrolling list: a track plus an accent handle,
         * so the scroll position is visible at a glance. */
        "QListWidget#slideList QScrollBar:vertical {"
        "  background: %1; width: 14px; margin: 6px 4px 6px 0;"
        "  border-radius: 7px;"
        "}"
        "QListWidget#slideList QScrollBar::handle:vertical {"
        "  background: %5; min-height: 44px; border-radius: 7px;"
        "}"
        "QScrollBar:vertical {"
        "  background: transparent; width: 10px; margin: 0; border: none;"
        "}"
        "QScrollBar::handle:vertical {"
        "  background: %3; min-height: 36px; border-radius: 5px;"
        "}"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {"
        "  height: 0;"
        "}"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {"
        "  background: transparent;"
        "}"
        "QToolTip { color: %2; background: %1; border: 1px solid %3; }")
        .arg(card, text1, border, hover, accent, accent2, ink, text3);
}
