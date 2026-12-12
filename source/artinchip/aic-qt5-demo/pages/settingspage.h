/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AIC_SETTINGSPAGE_H
#define AIC_SETTINGSPAGE_H

#include "pagebase.h"

class QButtonGroup;
class QLabel;
class QPushButton;
class QScrollArea;
class ToggleSwitch;

class SettingsPage : public PageBase
{
    Q_OBJECT

public:
    explicit SettingsPage(QWidget *parent = nullptr);

    QString title() const override;
    void onEnter() override;

private:
    void syncButtons();
    /* Drops the theme list out under the selector, or takes it away. */
    void setThemeListOpen(bool open);
    /* Re-frames the list in the current theme's colours. */
    void styleThemeList();

    /* The closed selector, the scrolling list it unfolds, and one entry
     * per ThemeManager::Theme in id order. */
    QPushButton *m_themeButton = nullptr;
    QScrollArea *m_themeList = nullptr;
    /* Holds the ten entries; it is also what says which one is current. */
    QButtonGroup *m_themeGroup = nullptr;
    ToggleSwitch *m_animSwitch = nullptr;
};

#endif // AIC_SETTINGSPAGE_H
