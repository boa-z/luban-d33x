/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "lv_artvg_cache_flush.h"

#if LV_USE_DRAW_ARTVG_PARTIAL_FLUSH

#include "src/draw/lv_draw_private.h"

void lv_artvg_flush_task_area(const lv_draw_task_t * t)
{
    lv_layer_t * layer = t->target_layer;
    lv_draw_buf_t * draw_buf;
    lv_area_t area;

    if(!layer || !layer->draw_buf)
        return;

    draw_buf = layer->draw_buf;

    /* _real_area is the transformed bounding box for scaled/rotated images */
    if(!lv_area_intersect(&area, &t->_real_area, &t->clip_area))
        return;

    lv_area_move(&area, -layer->buf_area.x1, -layer->buf_area.y1);

    lv_draw_buf_flush_cache(draw_buf, &area);
}

#endif /* LV_USE_DRAW_ARTVG_PARTIAL_FLUSH */
