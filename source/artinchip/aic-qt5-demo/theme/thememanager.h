/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AIC_THEMEMANAGER_H
#define AIC_THEMEMANAGER_H

#include <QObject>
#include <QString>

#include "tokens.h"

class ThemeManager : public QObject
{
    Q_OBJECT

public:
    /* Ids are what QSettings stores, so they are append-only.  The order is
     * also the order the settings page lists them in. */
    enum Theme {
        Dark = 0,     /* the shipped palette */
        Navy,
        Sky,
        Plum,
        Teal,
        Warm,
        Graphite,
        Mist,
        Paper,
        Light,
        ThemeCount
    };

    /* What a board with no stored choice starts on. */
    static constexpr Theme DefaultTheme = Dark;

    static ThemeManager &instance();

    Theme theme() const { return m_theme; }
    const Aic::Palette &palette() const { return m_palette; }
    bool animationsEnabled() const { return m_animations; }

    /* Themes with light surfaces: the page halos are mixed differently. */
    bool isDark() const;

    static int themeCount() { return ThemeCount; }
    static QString themeName(int id);
    /* Any theme's palette, for previews before it is selected. */
    static const Aic::Palette &themePalette(int id);

    void setTheme(Theme theme);
    void setAnimationsEnabled(bool enabled);

    /* Global stylesheet rebuilt from the active palette. */
    QString styleSheet() const;

signals:
    void themeChanged();
    void animationsChanged(bool enabled);

private:
    ThemeManager();

    void rebuildPalette();

    Theme m_theme = DefaultTheme;
    bool m_animations = true;
    Aic::Palette m_palette;
};

#endif // AIC_THEMEMANAGER_H
