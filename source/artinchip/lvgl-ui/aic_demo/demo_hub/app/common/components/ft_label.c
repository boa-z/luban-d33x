/*
 * Copyright (c) 2023-2025, ArtInChip Technology Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <unistd.h>
#include "lvgl.h"

#if LV_USE_FREETYPE

LV_FONT_DECLARE(NotoSanCJK_Medium_20);

lv_obj_t *ft_label_comp(lv_obj_t *parent, uint16_t weight, uint16_t style, const char *path)
{
    static bool ft_ready;
    static lv_font_t *ft_font;

    lv_obj_t *label = lv_label_create(parent);

    if (!ft_font && access(path, R_OK) == 0) {
        if (!ft_ready) {
            lv_freetype_init(LV_FREETYPE_CACHE_FT_GLYPH_CNT);
            ft_ready = true;
        }
        ft_font = lv_freetype_font_create(path, LV_FREETYPE_FONT_RENDER_MODE_BITMAP,
                                          weight, (lv_freetype_font_style_t)style);
    }

    /* The NotoSansSChinese TTF is not shipped with the SDK; fall back to the
     * compiled CJK font so Chinese labels still render. */
    lv_obj_set_style_text_font(label, ft_font ? ft_font : &NotoSanCJK_Medium_20, 0);

    return label;
}

#endif
