/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Design tokens shared by the whole demo.
 */

#ifndef AIC_TOKENS_H
#define AIC_TOKENS_H

#include <QColor>

namespace Aic {

struct Palette {
    QColor bg0;
    QColor bg1;
    QColor bg2;
    QColor card;
    QColor cardHover;
    QColor border;
    QColor text1;
    QColor text2;
    QColor text3;
    QColor accent;
    QColor accent2;
    QColor success;
    QColor warning;
    QColor danger;
    /* Text and glyphs painted on top of an accent fill.  Near-black while
     * the accents are light, white once one of them is dark enough that
     * black no longer reads. */
    QColor ink;
    /* The big entry cards (wifi page, media cards) are filled with their
     * own vertical gradient rather than the flat card colour. */
    QColor cardTop;
    QColor cardBottom;
};

namespace Metrics {
constexpr int NavWidth = 88;
constexpr int StatusHeight = 56;
constexpr int PageMargin = 24;
constexpr int CardRadius = 18;
constexpr int Gap = 16;
constexpr int TouchTarget = 48;
}

} // namespace Aic

#endif // AIC_TOKENS_H
