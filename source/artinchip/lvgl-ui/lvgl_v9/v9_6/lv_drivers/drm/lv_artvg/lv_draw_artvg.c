/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  ZeQuan Liang <zequan.liang@artinchip.com>
 */

/*
 * ARTVG Drawing Modes
 * ===================
 *
 * The render thread builds the commands in both modes, the mode only decides when a
 * task counts as finished.
 *
 * SYNC (LV_USE_DRAW_ARTVG_SYNC == 1):
 * -----------------------------------
 *   1. LVGL thread: dispatch() puts the task in the task_act slot, marks it
 *      IN_PROGRESS and wakes the render thread. While the slot is taken it reports
 *      0 (busy, not idle), so the core keeps building tasks; the LVGL thread only
 *      blocks in the drain loop's lv_draw_dispatch_wait_for_request().
 *   2. render thread: builds the commands, and every artvg_flush() is followed by a
 *      wait for the GPU, so the resources are freed on the spot.
 *   3. render thread: marks the task FINISHED, clears task_act and requests the next
 *      dispatch. "FINISHED" is true completion here.
 *
 * ASYNC (default):
 * ----------------
 *   1. LVGL thread: dispatch() takes the task, marks it QUEUED, pushes it on the
 *      task_for_render_ring and wakes the render thread.
 *   2. render thread: pops a task off the ring into task_act, builds the commands,
 *      artvg_flush() queues the batch (no wait).
 *   3. render thread: appends the task with the batch id artvg_flush() returned to the
 *      task_gpu_queue list, then clears task_act. "FINISHED" is not true completion.
 *   4. LVGL thread: the task_gpu_queue reap in dispatch() sees a completed batch and
 *      retires its task (FINISHED), the resource cache drops that batch's resources.
 *   5. No unit can make progress: LVGL calls wait_for_finish_cb, which waits for the
 *      GPU and releases the whole cache, so the draw task list always drains.
 *
 * Without an OS (LV_USE_OS == 0) there is no render thread: dispatch() builds and
 * submits the commands on the LVGL thread and waits for the batch before returning.
 *
 * Key Points:
 * -----------
 * - task_for_render_ring: the command buffer slots the LVGL thread fills and the render
 *   thread drains. dispatch() hands one task over per call as long as a slot is free, so
 *   the LVGL thread does not have to wait for the render thread to finish building the
 *   previous task's commands.
 * - task_act: the task the render thread is working on right now, NULL when it is idle.
 *   ASYNC clears it right after the submit, so building the next task's commands
 *   overlaps with the GPU still running the previous batch; SYNC clears it only after
 *   the GPU wait, so it marks true completion.
 * - task_gpu_queue: the tasks handed to the GPU in submit order, each with the batch id
 *   its resources hang off. ASYNC only.
 * - State QUEUED: a task is QUEUED from the moment it enters the ring, not from the
 *   moment the render thread submits it, because the ring is already this unit's command
 *   queue. The task stays in the layer task list as an ordering barrier: later tasks of
 *   this unit may overtake it (the ring and the GPU batches both run in FIFO order),
 *   tasks of other units may not.
 * - State IN_PROGRESS: SYNC reports this while the render thread draws, so overlapping
 *   tasks of every unit wait for it.
 * - State FINISHED: set only once the batch really completed.
 * - The task_gpu_queue tasks and their resources are two lock-free lists built the same
 *   way: the render thread appends at the tail, the LVGL thread unlinks completed
 *   entries from the head. The tail node is never unlinked, the render thread may
 *   still be appending to it.
 *
 * Serial + Parallel:
 * ------------------
 *   ARTVG: tasks are built one at a time by the render thread, batches execute in
 *         FIFO order
 *     SW:  tasks whose area does not overlap a submitted batch run in parallel
 */

#include "lv_draw_artvg.h"
#include "lv_artvg_cache.h"
#include "lv_draw_buf_artvg.h"
#if LV_USE_DRAW_ARTVG_LOTTIE
#include "lottie/lv_artvg_lottie_engine.h"
#endif

#if LV_USE_DRAW_ARTVG
#define DRAW_UNIT_ID_ARTVG 11

#include "src/osal/lv_os_private.h"

#if LV_USE_DRAW_ARTVG_VECTOR
#include "src/draw/lv_draw_vector_private.h"
#endif
#if LV_USE_DRAW_ARTVG_MASK_RECT
#endif

lv_draw_artvg_unit_t *s_artvg_unit = NULL;

static int32_t artvg_evaluate(lv_draw_unit_t *draw_unit, lv_draw_task_t *task);
static int32_t artvg_evaluate_impl(lv_draw_unit_t *draw_unit, lv_draw_task_t *task);
static int32_t artvg_dispatch(lv_draw_unit_t *draw_unit, lv_layer_t *layer);
static int32_t artvg_delete(lv_draw_unit_t *draw_unit);
static void artvg_execute_drawing(lv_draw_artvg_unit_t *u);

#if LV_ARTVG_ASYNC
static int32_t artvg_wait_and_release(lv_draw_unit_t *draw_unit);
static bool artvg_task_gpu_queue_append(artvg_task_gpu_queue_t *task_gpu_queue, lv_draw_task_t *task, uint32_t batch_id);
static bool artvg_task_gpu_queue_is_idle(artvg_task_gpu_queue_t *task_gpu_queue);
static void artvg_task_gpu_queue_reap(artvg_task_gpu_queue_t *task_gpu_queue, artvg_t *vg, uint32_t completed_batch);
static void artvg_task_gpu_queue_retire(artvg_task_gpu_queue_t *task_gpu_queue);
static void artvg_task_for_render_ring_push(artvg_task_for_render_ring_t *ring, lv_draw_task_t *task);
static bool artvg_task_for_render_ring_is_full(artvg_task_for_render_ring_t *ring);
static bool artvg_task_for_render_ring_is_empty(artvg_task_for_render_ring_t *ring);
static void artvg_task_for_render_ring_claim(artvg_task_for_render_ring_t *ring, lv_draw_artvg_unit_t *u);
static bool artvg_has_pending_work(lv_draw_artvg_unit_t *u, const lv_layer_t *layer, uint32_t completed_batch);
#endif

#if LV_USE_OS
static void artvg_render_thread_cb(void *ptr);
#endif

#define _draw_info LV_GLOBAL_DEFAULT()->draw_info

static void lv_artvg_init(lv_draw_artvg_unit_t *unit)
{
    unit->vg = artvg_create();
    if (!unit->vg) {
        LV_LOG_ERROR("create artvg device fail");
        return;
    }

    artvg_enable_vector_buffer_pool(unit->vg, 512, 256);
    artvg_enable_edge_buffer_pool(unit->vg, 256 * 4 * 600);

#if !LV_USE_DRAW_ARTVG_SYNC
    unit->resource_cache = lv_artvg_cache_create(unit->vg);
    if (!unit->resource_cache) {
        LV_LOG_ERROR("create artvg resource cache fail");
    }
#endif

#if LV_USE_DRAW_ARTVG_BITMAP_FONT_CACHE
    lv_artvg_bitmap_font_cache_init(unit, LV_ARTVG_BITMAP_FONT_CACHE_CNT);
#endif

#if LV_USE_DRAW_ARTVG_LABEL
    lv_draw_artvg_label_init(unit);
#endif

#if LV_USE_DRAW_ARTVG_STROKE_CACHE
    lv_artvg_stroke_init(unit, LV_ARTVG_STROKE_CACHE_CNT);
#endif

}

static void lv_artvg_deinit(void)
{
    if (!s_artvg_unit)
        return;

#if !LV_USE_DRAW_ARTVG_SYNC
    if (s_artvg_unit->resource_cache) {
        lv_artvg_cache_destroy(s_artvg_unit->resource_cache);
        s_artvg_unit->resource_cache = NULL;
    }
#endif

#if LV_USE_DRAW_ARTVG_STROKE_CACHE
    if(s_artvg_unit->stroke_cache) {
        lv_artvg_stroke_deinit(s_artvg_unit);
    }
#endif

#if LV_USE_DRAW_ARTVG_BITMAP_FONT_CACHE
    if (s_artvg_unit->bitmap_font_cache) {
        lv_artvg_bitmap_font_cache_deinit(s_artvg_unit);
    }
#endif

    if (s_artvg_unit->vg) {
        artvg_destroy(s_artvg_unit->vg);
        s_artvg_unit->vg = NULL;
    }
}

void lv_draw_artvg_init(void)
{
    lv_draw_artvg_unit_t *draw_artvg_unit = lv_draw_create_unit(sizeof(lv_draw_artvg_unit_t));
    draw_artvg_unit->base_unit.name = "ARTVG";
    draw_artvg_unit->base_unit.evaluate_cb = artvg_evaluate;
    draw_artvg_unit->base_unit.dispatch_cb = artvg_dispatch;
    draw_artvg_unit->base_unit.delete_cb = LV_USE_OS ? artvg_delete : NULL;
#if LV_ARTVG_ASYNC
    draw_artvg_unit->base_unit.wait_for_finish_cb = artvg_wait_and_release;
#endif

    s_artvg_unit = draw_artvg_unit;
    lv_artvg_init(draw_artvg_unit);

#if LV_USE_DRAW_ARTVG_BUF_HANDLER
    lv_draw_buf_artvg_init_handlers();
#endif

#if LV_USE_DRAW_ARTVG_LOTTIE
    lv_artvg_lottie_engine_register();
#endif

#if LV_USE_OS
    lv_thread_init(&draw_artvg_unit->thread, "lv_artvg", LV_THREAD_PRIO_HIGH, artvg_render_thread_cb, 8 * 1024, draw_artvg_unit);
#endif
}

void lv_draw_artvg_deinit(void)
{
#if LV_USE_DRAW_ARTVG_BUF_HANDLER
    lv_draw_buf_artvg_deinit_handlers();
#endif
    lv_artvg_deinit();
}

static bool artvg_draw_fill_supported(const lv_draw_fill_dsc_t *draw_dsc)
{
    /* ARTVG supports only linear gradient fill */
    if (draw_dsc->grad.dir == LV_GRAD_DIR_RADIAL ||
        draw_dsc->grad.dir == LV_GRAD_DIR_CONICAL) {
        return false;  /* not supported */
    }

    /* Check if all gradient stops have the same opa
     * ArtVG uses single LUT for color+alpha interpolation
     * Cannot handle per-stop different opa like SW does */
    if (draw_dsc->grad.dir != LV_GRAD_DIR_NONE && draw_dsc->grad.stops_count > 0) {
        lv_opa_t first_opa = draw_dsc->grad.stops[0].opa;
        for (uint32_t i = 1; i < draw_dsc->grad.stops_count; i++) {
            if (draw_dsc->grad.stops[i].opa != first_opa) {
                return false;
            }
        }
    }

    return true;
}

static bool artvg_draw_img_supported(const lv_draw_image_dsc_t *draw_dsc)
{
    if (!lv_artvg_blend_mode_supported(draw_dsc->blend_mode)) {
        return false;
    }

    if (draw_dsc->colorkey) {
        if (draw_dsc->colorkey->low.red != draw_dsc->colorkey->high.red ||
            draw_dsc->colorkey->low.green != draw_dsc->colorkey->high.green ||
            draw_dsc->colorkey->low.blue != draw_dsc->colorkey->high.blue) {
            return false;
        }
    }

    lv_image_src_t src_type = lv_image_src_get_type(draw_dsc->src);

    if (src_type == LV_IMAGE_SRC_FILE)
        return true;

    if (src_type == LV_IMAGE_SRC_VARIABLE) {
        const lv_image_dsc_t *img_dsc = (const lv_image_dsc_t *)draw_dsc->src;
        if(img_dsc->header.flags & LV_IMAGE_FLAGS_USER8)
            return true;  /* MPP decoder output */
        if(img_dsc->header.flags & LV_IMAGE_FLAGS_USER7)
            return true;  /* artvg DMA-BUF draw buffer */
        if(lv_artvg_drm_disp_buf_phy_addr(img_dsc->data) != 0)
            return true;  /* display/registered buffer */
        return false;     /* plain C-array in .rodata: hand over to SW */
    }

    return false;
}

static int32_t artvg_evaluate_impl(lv_draw_unit_t *u, lv_draw_task_t *t)
{
    lv_draw_artvg_unit_t *draw_artvg_unit = (lv_draw_artvg_unit_t *)u;

    if (!draw_artvg_unit->vg) {
        return 0;
    }

    const lv_draw_dsc_base_t *draw_dsc_base = (lv_draw_dsc_base_t *)t->draw_dsc;
    if (!draw_dsc_base || !draw_dsc_base->layer) {
        return 0;
    }

    if (!artvg_dst_fmt_supported(draw_dsc_base->layer->color_format))
        return 0;

    lv_draw_buf_t *dest_buf = draw_dsc_base->layer->draw_buf;
    if (dest_buf && !lv_artvg_draw_buf_supported(dest_buf))
        return 0;

    switch(t->type) {
#if LV_USE_DRAW_ARTVG_FILL
        case LV_DRAW_TASK_TYPE_FILL: {
                const lv_draw_fill_dsc_t * draw_dsc = (lv_draw_fill_dsc_t *) t->draw_dsc;

                /* FILL is solid color fill, YUV format is not supported */
                if (LV_COLOR_FORMAT_IS_YUV(draw_dsc->base.layer->color_format)) {
                    return 0;
                }

                if (!artvg_draw_fill_supported(draw_dsc)) {
                    return 0;
                }

                if (t->preference_score > 70) {
                    t->preference_score = 70;
                    t->preferred_draw_unit_id = DRAW_UNIT_ID_ARTVG;
                }
                return 1;
            }
#endif

#if LV_USE_DRAW_ARTVG_ARC
        case LV_DRAW_TASK_TYPE_ARC: {
                const lv_draw_arc_dsc_t *draw_dsc = (lv_draw_arc_dsc_t *)t->draw_dsc;

                if (draw_dsc->img_src) {
                    if (lv_image_src_get_type(draw_dsc->img_src) == LV_IMAGE_SRC_UNKNOWN)
                        return 0;
                }

                if (t->preference_score > 70) {
                    t->preference_score = 70;
                    t->preferred_draw_unit_id = DRAW_UNIT_ID_ARTVG;
                }
                return 1;
            }
#endif

#if LV_USE_DRAW_ARTVG_LINE
        case LV_DRAW_TASK_TYPE_LINE: {
                if (t->preference_score > 70) {
                    t->preference_score = 70;
                    t->preferred_draw_unit_id = DRAW_UNIT_ID_ARTVG;
                }
                return 1;
            }
#endif /* LV_USE_DRAW_ARTVG_LINE */

#if LV_USE_DRAW_ARTVG_TRIANGLE
        case LV_DRAW_TASK_TYPE_TRIANGLE: {
                const lv_draw_triangle_dsc_t *draw_dsc = (lv_draw_triangle_dsc_t *)t->draw_dsc;

                /* Inline gradient check using correct triangle dsc type */
                if (draw_dsc->grad.dir == LV_GRAD_DIR_RADIAL ||
                    draw_dsc->grad.dir == LV_GRAD_DIR_CONICAL) {
                    return 0;
                }
                if (draw_dsc->grad.dir != LV_GRAD_DIR_NONE && draw_dsc->grad.stops_count > 0) {
                    lv_opa_t first_opa = draw_dsc->grad.stops[0].opa;
                    for (uint32_t i = 1; i < draw_dsc->grad.stops_count; i++) {
                        if (draw_dsc->grad.stops[i].opa != first_opa) {
                            return 0;
                        }
                    }
                }

                if (t->preference_score > 70) {
                    t->preference_score = 70;
                    t->preferred_draw_unit_id = DRAW_UNIT_ID_ARTVG;
                }
                return 1;
            }
#endif /* LV_USE_DRAW_ARTVG_TRIANGLE */

#if LV_USE_DRAW_ARTVG_BORDER
        case LV_DRAW_TASK_TYPE_BORDER: {
                const lv_draw_border_dsc_t *draw_dsc = (lv_draw_border_dsc_t *)t->draw_dsc;

                if (draw_dsc->opa <= LV_OPA_MIN || draw_dsc->width == 0 ||
                    draw_dsc->side == LV_BORDER_SIDE_NONE)
                    return 0;

                if (t->preference_score > 70) {
                    t->preference_score = 70;
                    t->preferred_draw_unit_id = DRAW_UNIT_ID_ARTVG;
                }
                return 1;
            }
#endif /* LV_USE_DRAW_ARTVG_BORDER */

#if LV_USE_DRAW_ARTVG_BOX_SHADOW
        case LV_DRAW_TASK_TYPE_BOX_SHADOW: {
                if (t->preference_score > 70) {
                    t->preference_score = 70;
                    t->preferred_draw_unit_id = DRAW_UNIT_ID_ARTVG;
                }
                return 1;
            }
#endif /* LV_USE_DRAW_ARTVG_BOX_SHADOW */

#if LV_USE_DRAW_ARTVG_MASK_RECT
        case LV_DRAW_TASK_TYPE_MASK_RECTANGLE: {
                if (t->preference_score > 70) {
                    t->preference_score = 70;
                    t->preferred_draw_unit_id = DRAW_UNIT_ID_ARTVG;
                }
                return 1;
            }
#endif /* LV_USE_DRAW_ARTVG_MASK_RECT */

#if LV_USE_DRAW_ARTVG_LAYER
        case LV_DRAW_TASK_TYPE_LAYER: {
                const lv_draw_image_dsc_t *draw_dsc = (lv_draw_image_dsc_t *)t->draw_dsc;
                lv_layer_t *layer_src = (lv_layer_t *)draw_dsc->src;

                if (!layer_src) {
                    return 0;
                }

                if (!layer_src->draw_buf || !lv_artvg_draw_buf_supported(layer_src->draw_buf)) {
                    return 0;
                }

                if (!artvg_src_fmt_supported(layer_src->color_format)) {
                    return 0;
                }

                if (!lv_artvg_blend_mode_supported(draw_dsc->blend_mode)) {
                    return 0;
                }

                /* Check stride alignment for non-YUV formats */
                if (draw_dsc->header.cf < LV_COLOR_FORMAT_YUV_START) {
                    if (draw_dsc->header.stride % 8) {
                        return 0;
                    }
                }

                if (t->preference_score > 70) {
                    t->preference_score = 70;
                    t->preferred_draw_unit_id = DRAW_UNIT_ID_ARTVG;
                }
                return 1;
            }
#endif /* LV_USE_DRAW_ARTVG_LAYER */
#if LV_USE_DRAW_ARTVG_LETTER || LV_USE_DRAW_ARTVG_LABEL
        case LV_DRAW_TASK_TYPE_LABEL: {
                if(t->preference_score > 70) {
                    t->preference_score = 70;
                    t->preferred_draw_unit_id = DRAW_UNIT_ID_ARTVG;
                }
                return 1;
            }
#endif /* LV_USE_DRAW_ARTVG_LETTER || LV_USE_DRAW_ARTVG_LABEL */

#if LV_USE_DRAW_ARTVG_VECTOR
        case LV_DRAW_TASK_TYPE_VECTOR: {
                const lv_draw_vector_dsc_t *vdsc = (lv_draw_vector_dsc_t *)t->draw_dsc;

                if(!vdsc->task_list)
                    return 0;

                lv_draw_vector_subtask_t *sub = lv_ll_get_head(vdsc->task_list);
                while(sub) {
                    /* Check fill_dsc gradient compatibility */
                    if(sub->ctx.fill_dsc.opa > LV_OPA_TRANSP) {
                        if(sub->ctx.fill_dsc.style == LV_VECTOR_DRAW_STYLE_GRADIENT) {
                            if(sub->ctx.fill_dsc.gradient.style == LV_VECTOR_GRADIENT_STYLE_RADIAL)
                                return 0;

                            if(sub->ctx.fill_dsc.gradient.stops_count > 0) {
                                lv_opa_t first = sub->ctx.fill_dsc.gradient.stops[0].opa;
                                for(uint16_t j = 1; j < sub->ctx.fill_dsc.gradient.stops_count; j++) {
                                    if(sub->ctx.fill_dsc.gradient.stops[j].opa != first)
                                        return 0;
                                }
                            }
                        }

                        if (sub->ctx.fill_dsc.style == LV_VECTOR_DRAW_STYLE_PATTERN) {
                            const lv_draw_image_dsc_t *img_dsc = &sub->ctx.fill_dsc.img_dsc;
                            if (lv_image_src_get_type(img_dsc->src) == LV_IMAGE_SRC_UNKNOWN)
                                return 0;
                        }
                    }

                    /* Check stroke_dsc gradient compatibility (stroke expands to fill) */
                    if(sub->ctx.stroke_dsc.opa > LV_OPA_TRANSP) {
                        if(sub->ctx.stroke_dsc.style == LV_VECTOR_DRAW_STYLE_GRADIENT) {
                            if(sub->ctx.stroke_dsc.gradient.style == LV_VECTOR_GRADIENT_STYLE_RADIAL)
                                return 0;

                            if(sub->ctx.stroke_dsc.gradient.stops_count > 0) {
                                lv_opa_t first = sub->ctx.stroke_dsc.gradient.stops[0].opa;
                                for(uint16_t j = 1; j < sub->ctx.stroke_dsc.gradient.stops_count; j++) {
                                    if(sub->ctx.stroke_dsc.gradient.stops[j].opa != first)
                                        return 0;
                                }
                            }
                        }
                        /* Pattern stroke is not supported */
                        if(sub->ctx.stroke_dsc.style == LV_VECTOR_DRAW_STYLE_PATTERN)
                            return 0;
                    }

                    sub = lv_ll_get_next(vdsc->task_list, sub);
                }

                if(t->preference_score > 70) {
                    t->preference_score = 70;
                    t->preferred_draw_unit_id = DRAW_UNIT_ID_ARTVG;
                }
                return 1;
            }
#endif /* LV_USE_DRAW_ARTVG_VECTOR */

#if LV_USE_DRAW_ARTVG_IMAGE
        case LV_DRAW_TASK_TYPE_IMAGE: {
                const lv_draw_image_dsc_t *draw_dsc = (lv_draw_image_dsc_t *)t->draw_dsc;

                if (!artvg_src_fmt_supported(draw_dsc->header.cf)) {
                    return 0;
                }

                /* bitmap_mask_src only handled in LAYER path, not IMAGE direct */
                if (draw_dsc->bitmap_mask_src) {
                    return 0;
                }

                if (!artvg_draw_img_supported(draw_dsc)) {
                    return 0;
                }

                if (t->preference_score > 70) {
                    t->preference_score = 70;
                    t->preferred_draw_unit_id = DRAW_UNIT_ID_ARTVG;
                }
                return 1;
            }
#endif /* LV_USE_DRAW_ARTVG_IMAGE */

        default:
            return 0;
    }

    return 0;
}

static int32_t artvg_evaluate(lv_draw_unit_t *u, lv_draw_task_t *t)
{
    int32_t ret = artvg_evaluate_impl(u, t);

    return ret;
}

#if LV_ARTVG_ASYNC
static void artvg_release_all(lv_draw_artvg_unit_t *u)
{
    uint32_t batch_id = __atomic_load_n(&u->task_gpu_queue.batch_id, __ATOMIC_ACQUIRE);
    if(batch_id != 0) {
        LV_PROFILER_DRAW_BEGIN_TAG("artvg_wait");
        artvg_wait_batch_finish(u->vg, batch_id);
        LV_PROFILER_DRAW_END_TAG("artvg_wait");
    }

    artvg_task_gpu_queue_retire(&u->task_gpu_queue);
    if(u->resource_cache) {
        lv_artvg_cache_cleanup_all(u->resource_cache);
    }
}

#endif /* LV_ARTVG_ASYNC */

static inline uint32_t artvg_submitted_batch(lv_draw_artvg_unit_t *u)
{
    uint32_t batch_id = 0;

    artvg_get_flush_batch(u->vg, &batch_id);
    return batch_id;
}

static inline void execute_drawing_unit(lv_draw_artvg_unit_t *u)
{
    LV_PROFILER_DRAW_BEGIN_TAG("artvg_exec_unit");

    lv_draw_task_t *task = __atomic_load_n(&u->task_act, __ATOMIC_ACQUIRE);

    artvg_execute_drawing(u);

#if LV_ARTVG_ASYNC
    if(u->resource_cache) {
        artvg_task_gpu_queue_append(&u->task_gpu_queue, task, artvg_submitted_batch(u));
    }
#else
    task->state = LV_DRAW_TASK_STATE_FINISHED;
#endif

    __atomic_store_n(&u->task_act, NULL, __ATOMIC_RELEASE);

    lv_draw_dispatch_request();
    LV_PROFILER_DRAW_END_TAG("artvg_exec_unit");
}

static int32_t artvg_dispatch(lv_draw_unit_t *draw_unit, lv_layer_t *layer)
{
    LV_PROFILER_DRAW_BEGIN_TAG("artvg_dispatch");
    lv_draw_artvg_unit_t *draw_artvg_unit = (lv_draw_artvg_unit_t *)draw_unit;

#if LV_ARTVG_ASYNC
    uint32_t completed_batch = 0;
    if(!artvg_task_gpu_queue_is_idle(&draw_artvg_unit->task_gpu_queue)) {
        if(draw_artvg_unit->resource_cache) {
            completed_batch = lv_artvg_cache_cleanup(draw_artvg_unit->resource_cache);
        }

        artvg_task_gpu_queue_reap(&draw_artvg_unit->task_gpu_queue, draw_artvg_unit->vg, completed_batch);
    }

    if(artvg_task_for_render_ring_is_full(&draw_artvg_unit->task_for_render_ring)) {
        LV_PROFILER_DRAW_END_TAG("artvg_dispatch");
        return 0;
    }
#else
    if(__atomic_load_n(&draw_artvg_unit->task_act, __ATOMIC_ACQUIRE)) {
        LV_PROFILER_DRAW_END_TAG("artvg_dispatch");
        return 0;
    }
#endif

    // Find next ARTVG task (is_independent checks area overlap)
    lv_draw_task_t *t = lv_draw_get_next_available_task(layer, NULL, DRAW_UNIT_ID_ARTVG);
    if(t == NULL || t->preferred_draw_unit_id != DRAW_UNIT_ID_ARTVG) {
#if LV_ARTVG_ASYNC
        if(artvg_has_pending_work(draw_artvg_unit, layer, completed_batch)) {
            LV_PROFILER_DRAW_END_TAG("artvg_dispatch");
            return 0;
        }
#endif
        LV_PROFILER_DRAW_END_TAG("artvg_dispatch");
        return LV_DRAW_UNIT_IDLE;
    }

    void *buf = lv_draw_layer_alloc_buf(layer);
    if(buf == NULL) {
#if LV_ARTVG_ASYNC
        if(artvg_has_pending_work(draw_artvg_unit, layer, completed_batch)) {
            LV_PROFILER_DRAW_END_TAG("artvg_dispatch");
            return 0;
        }
#endif
        LV_PROFILER_DRAW_END_TAG("artvg_dispatch");
        return LV_DRAW_UNIT_IDLE;
    }
    if(!lv_artvg_draw_buf_supported(layer->draw_buf)) {
#if LV_ARTVG_ASYNC
        artvg_wait_and_release(draw_unit);
#endif
        t->preferred_draw_unit_id = LV_DRAW_UNIT_NONE;
        LV_PROFILER_DRAW_END_TAG("artvg_dispatch");
        return LV_DRAW_UNIT_IDLE;
    }

#if LV_ARTVG_ASYNC
    t->state = LV_DRAW_TASK_STATE_QUEUED;
    artvg_task_for_render_ring_push(&draw_artvg_unit->task_for_render_ring, t);
#else
    t->state = LV_DRAW_TASK_STATE_IN_PROGRESS;
    __atomic_store_n(&draw_artvg_unit->task_act, t, __ATOMIC_RELEASE);
#endif

#if LV_USE_OS
    if(draw_artvg_unit->inited)
        lv_thread_sync_signal(&draw_artvg_unit->sync);

    LV_PROFILER_DRAW_END_TAG("artvg_dispatch");
    return 0;
#else
    execute_drawing_unit(draw_artvg_unit);
    LV_PROFILER_DRAW_END_TAG("artvg_dispatch");
    return 1;
#endif
}

static int32_t artvg_delete(lv_draw_unit_t *draw_unit)
{
    lv_draw_artvg_unit_t * draw_artvg_unit = (lv_draw_artvg_unit_t *) draw_unit;

#if LV_USE_OS
    draw_artvg_unit->exit_status = true;

    if(draw_artvg_unit->inited)
        lv_thread_sync_signal(&draw_artvg_unit->sync);

    lv_result_t res = lv_thread_delete(&draw_artvg_unit->thread);
#endif

#if LV_ARTVG_ASYNC
    artvg_release_all(draw_artvg_unit);
#endif

#if !LV_USE_DRAW_ARTVG_SYNC
    if(draw_artvg_unit->resource_cache) {
        lv_artvg_cache_destroy(draw_artvg_unit->resource_cache);
        draw_artvg_unit->resource_cache = NULL;
    }
#endif

    if(draw_artvg_unit->vg) {
        artvg_destroy(draw_artvg_unit->vg);
        draw_artvg_unit->vg = NULL;
    }

#if LV_USE_OS
    return res;
#else
    LV_UNUSED(draw_unit);
    return 0;
#endif
}

static void artvg_execute_drawing(lv_draw_artvg_unit_t *u)
{
    lv_draw_task_t *t = __atomic_load_n(&u->task_act, __ATOMIC_ACQUIRE);

    /* remember draw unit for access to unit's context */
    t->draw_unit = (lv_draw_unit_t *)u;

    switch (t->type) {
#if LV_USE_DRAW_ARTVG_FILL
        case LV_DRAW_TASK_TYPE_FILL:
            LV_PROFILER_DRAW_BEGIN_TAG("artvg_fill");
            lv_draw_artvg_fill(t, t->draw_dsc, &t->area);
            LV_PROFILER_DRAW_END_TAG("artvg_fill");
            break;
#endif /* LV_USE_DRAW_ARTVG_FILL */
#if LV_USE_DRAW_ARTVG_ARC
        case LV_DRAW_TASK_TYPE_ARC:
            LV_PROFILER_DRAW_BEGIN_TAG("artvg_arc");
            lv_draw_artvg_arc(t, t->draw_dsc, &t->area);
            LV_PROFILER_DRAW_END_TAG("artvg_arc");
            break;
#endif /* LV_USE_DRAW_ARTVG_ARC */
#if LV_USE_DRAW_ARTVG_LINE
        case LV_DRAW_TASK_TYPE_LINE:
            LV_PROFILER_DRAW_BEGIN_TAG("artvg_line");
            lv_draw_artvg_line(t, t->draw_dsc);
            LV_PROFILER_DRAW_END_TAG("artvg_line");
            break;
#endif /* LV_USE_DRAW_ARTVG_LINE */
#if LV_USE_DRAW_ARTVG_TRIANGLE
        case LV_DRAW_TASK_TYPE_TRIANGLE:
            LV_PROFILER_DRAW_BEGIN_TAG("artvg_triangle");
            lv_draw_artvg_triangle(t, t->draw_dsc);
            LV_PROFILER_DRAW_END_TAG("artvg_triangle");
            break;
#endif /* LV_USE_DRAW_ARTVG_TRIANGLE */
#if LV_USE_DRAW_ARTVG_BORDER
        case LV_DRAW_TASK_TYPE_BORDER:
            LV_PROFILER_DRAW_BEGIN_TAG("artvg_border");
            lv_draw_artvg_border(t, t->draw_dsc, &t->area);
            LV_PROFILER_DRAW_END_TAG("artvg_border");
            break;
#endif /* LV_USE_DRAW_ARTVG_BORDER */
#if LV_USE_DRAW_ARTVG_BOX_SHADOW
        case LV_DRAW_TASK_TYPE_BOX_SHADOW:
            LV_PROFILER_DRAW_BEGIN_TAG("artvg_box_shadow");
            lv_draw_artvg_box_shadow(t, t->draw_dsc, &t->area);
            LV_PROFILER_DRAW_END_TAG("artvg_box_shadow");
            break;
#endif /* LV_USE_DRAW_ARTVG_BOX_SHADOW */
#if LV_USE_DRAW_ARTVG_MASK_RECT
        case LV_DRAW_TASK_TYPE_MASK_RECTANGLE:
            LV_PROFILER_DRAW_BEGIN_TAG("artvg_mask_rect");
            lv_draw_artvg_mask_rect(t, lv_draw_task_get_mask_rect_dsc(t), &t->area);
            LV_PROFILER_DRAW_END_TAG("artvg_mask_rect");
            break;
#endif /* LV_USE_DRAW_ARTVG_MASK_RECT */
#if LV_USE_DRAW_ARTVG_IMAGE
        case LV_DRAW_TASK_TYPE_IMAGE:
            LV_PROFILER_DRAW_BEGIN_TAG("artvg_img");
            lv_draw_artvg_img(t, t->draw_dsc, &t->area);
            LV_PROFILER_DRAW_END_TAG("artvg_img");
            break;
#endif /* LV_USE_DRAW_ARTVG_IMAGE */
#if LV_USE_DRAW_ARTVG_LAYER
        case LV_DRAW_TASK_TYPE_LAYER:
            LV_PROFILER_DRAW_BEGIN_TAG("artvg_layer");
            lv_draw_artvg_layer(t, t->draw_dsc, &t->area);
            LV_PROFILER_DRAW_END_TAG("artvg_layer");
            break;
#endif /* LV_USE_DRAW_ARTVG_LAYER */
#if LV_USE_DRAW_ARTVG_LABEL
        case LV_DRAW_TASK_TYPE_LABEL:
            LV_PROFILER_DRAW_BEGIN_TAG("artvg_label");
            lv_draw_artvg_label(t, t->draw_dsc, &t->area);
            LV_PROFILER_DRAW_END_TAG("artvg_label");
            break;
#endif /* LV_USE_DRAW_ARTVG_LABEL */
#if LV_USE_DRAW_ARTVG_VECTOR
        case LV_DRAW_TASK_TYPE_VECTOR:
            LV_PROFILER_DRAW_BEGIN_TAG("artvg_vector");
            lv_draw_artvg_vector(t, t->draw_dsc);
            LV_PROFILER_DRAW_END_TAG("artvg_vector");
            break;
#endif /* LV_USE_DRAW_ARTVG_VECTOR */
        default:
            break;
    }
}

#if LV_USE_OS
static bool artvg_render_thread_has_work(lv_draw_artvg_unit_t *u)
{
#if LV_ARTVG_ASYNC
    return !artvg_task_for_render_ring_is_empty(&u->task_for_render_ring);
#else
    return __atomic_load_n(&u->task_act, __ATOMIC_ACQUIRE) != NULL;
#endif
}

static void artvg_render_thread_cb(void *ptr)
{
    lv_draw_artvg_unit_t *u = ptr;

    lv_thread_sync_init(&u->sync);
    u->inited = true;

    while(1) {
        while (!artvg_render_thread_has_work(u)) {
            if(u->exit_status)
                break;

            lv_thread_sync_wait(&u->sync);
        }

        if (u->exit_status) {
            break;
        }

#if LV_ARTVG_ASYNC
        artvg_task_for_render_ring_claim(&u->task_for_render_ring, u);
#endif

        execute_drawing_unit(u);
    }

    u->inited = false;
    lv_thread_sync_delete(&u->sync);
    LV_LOG_INFO("Exit artvg draw thread.");
}
#endif

void lv_draw_artvg_rotate(const void *src_buf, void *dest_buf, int32_t src_width, int32_t src_height,
                          int32_t src_stride, int32_t dest_stride, lv_display_rotation_t rotation,
                          lv_color_format_t cf)
{
    if(!s_artvg_unit || !s_artvg_unit->vg) {
        LV_LOG_ERROR("artvg not initialized");
        return;
    }

    enum mpp_pixel_format fmt = lv_fmt_to_mpp_fmt(cf);

    /* build source buffer */
    struct mpp_buf src = { 0 };
    src.buf_type = lv_artvg_drm_disp_buf_type();
    if(src.buf_type == MPP_PHY_ADDR)
        src.phy_addr[0] = lv_artvg_drm_disp_buf_phy_addr((const uint8_t *)src_buf);
    else
        src.fd[0] = lv_artvg_drm_disp_buf_fd((const uint8_t *)src_buf);

    src.stride[0] = (unsigned int)src_stride;
    src.size.width = src_width;
    src.size.height = src_height;
    src.format = fmt;
    src.crop_en = 0;

    if(src.buf_type == MPP_DMA_BUF_FD && src.fd[0] <= 0) {
        LV_LOG_ERROR("invalid src buffer fd");
        return;
    }

    /* build dest buffer - swap width/height for 90/270 degree rotation */
    struct mpp_buf dst = { 0 };
    dst.buf_type = lv_artvg_drm_disp_buf_type();
    if(dst.buf_type == MPP_PHY_ADDR)
        dst.phy_addr[0] = lv_artvg_drm_disp_buf_phy_addr((const uint8_t *)dest_buf);
    else
        dst.fd[0] = lv_artvg_drm_disp_buf_fd((const uint8_t *)dest_buf);

    dst.stride[0] = (unsigned int)dest_stride;
    dst.format = fmt;
    dst.crop_en = 0;

    if(dst.buf_type == MPP_DMA_BUF_FD && dst.fd[0] <= 0) {
        LV_LOG_ERROR("invalid dst buffer fd");
        return;
    }

    /* set dest width/height based on rotation */
    if(rotation == LV_DISPLAY_ROTATION_90 || rotation == LV_DISPLAY_ROTATION_270) {
        dst.size.width = src_height;
        dst.size.height = src_width;
    }
    else {
        dst.size.width = src_width;
        dst.size.height = src_height;
    }

    /* configure blit control - set rotation angle */
    artvg_blit_ctl_t blit_ctl = { 0 };
    blit_ctl.mirror = ARTVG_MIRROR_NONE;

    switch(rotation) {
    case LV_DISPLAY_ROTATION_0:
        blit_ctl.rotate = ARTVG_ROTATE_0;
        break;
    case LV_DISPLAY_ROTATION_90:
        /* LVGL counter-clockwise 90 degrees = ARTVG clockwise 270 degrees */
        blit_ctl.rotate = ARTVG_ROTATE_270;
        break;
    case LV_DISPLAY_ROTATION_180:
        blit_ctl.rotate = ARTVG_ROTATE_180;
        break;
    case LV_DISPLAY_ROTATION_270:
        /* LVGL counter-clockwise 270 degrees = ARTVG clockwise 90 degrees */
        blit_ctl.rotate = ARTVG_ROTATE_90;
        break;
    default:
        blit_ctl.rotate = ARTVG_ROTATE_0;
        break;
    }

    /* configure alpha blending - copy mode */
    artvg_ctrl_t ctrl = { 0 };
    ctrl.alpha_en = 0;  /* disable alpha blending */
    ctrl.alpha_rules = ARTVG_BLEND_SRC_OVER;

    /* execute blit */
    artvg_error_t err = artvg_blit(s_artvg_unit->vg, &src, &dst, NULL, &ctrl, &blit_ctl);
    if(err != ARTVG_SUCCESS) {
        LV_LOG_ERROR("artvg_blit failed: %d", err);
        return;
    }

    err = artvg_flush(s_artvg_unit->vg);
    if(err != ARTVG_SUCCESS) {
        LV_LOG_ERROR("artvg_flush failed: %d", err);
    }

    /* sync wait for completion */
    err = artvg_wait_finish(s_artvg_unit->vg);
    if(err != ARTVG_SUCCESS) {
        LV_LOG_ERROR("artvg_wait_finish failed: %d", err);
    }
}

void lv_draw_artvg_buf_clear(lv_draw_buf_t * draw_buf, const lv_area_t * a)
{
    if(!s_artvg_unit || !s_artvg_unit->vg) {
        LV_LOG_ERROR("artvg not initialized");
        return;
    }

    struct mpp_buf src = {0};
    lv_artvg_mpp_buf_init(&src, draw_buf);
    lv_artvg_mpp_buf_set_crop(&src, a);

    artvg_error_t err = artvg_clear(s_artvg_unit->vg, &src, 0x0);
    if(err != ARTVG_SUCCESS) {
        LV_LOG_ERROR("artvg_clear failed: %d", err);
        return;
    }
    err = artvg_flush(s_artvg_unit->vg);
    if(err != ARTVG_SUCCESS) {
        LV_LOG_ERROR("artvg_flush failed: %d", err);
    }

    /* sync wait for completion */
    err = artvg_wait_finish(s_artvg_unit->vg);
    if(err != ARTVG_SUCCESS) {
        LV_LOG_ERROR("artvg_wait_finish failed: %d", err);
    }
}

#if LV_ARTVG_ASYNC
static bool artvg_task_for_render_ring_is_full(artvg_task_for_render_ring_t *ring)
{
    uint32_t tail = __atomic_load_n(&ring->tail, __ATOMIC_ACQUIRE);
    uint32_t head = __atomic_load_n(&ring->head, __ATOMIC_ACQUIRE);

    return (uint32_t)(tail - head) == ARTVG_TASK_FOR_RENDER_RING_SIZE;
}

static bool artvg_task_for_render_ring_is_empty(artvg_task_for_render_ring_t *ring)
{
    return __atomic_load_n(&ring->head, __ATOMIC_ACQUIRE) ==
           __atomic_load_n(&ring->tail, __ATOMIC_ACQUIRE);
}

static void artvg_task_for_render_ring_push(artvg_task_for_render_ring_t *ring, lv_draw_task_t *task)
{
    uint32_t tail = __atomic_load_n(&ring->tail, __ATOMIC_RELAXED);

    ring->slots[tail & (ARTVG_TASK_FOR_RENDER_RING_SIZE - 1)] = task;
    __atomic_store_n(&ring->tail, tail + 1, __ATOMIC_RELEASE);
}

static void artvg_task_for_render_ring_claim(artvg_task_for_render_ring_t *ring, lv_draw_artvg_unit_t *u)
{
    uint32_t head = __atomic_load_n(&ring->head, __ATOMIC_RELAXED);

    __atomic_store_n(&u->task_act, ring->slots[head & (ARTVG_TASK_FOR_RENDER_RING_SIZE - 1)], __ATOMIC_RELEASE);
    __atomic_store_n(&ring->head, head + 1, __ATOMIC_RELEASE);
}

static bool artvg_has_pending_work(lv_draw_artvg_unit_t *u, const lv_layer_t *layer, uint32_t completed_batch)
{
    if(!artvg_task_for_render_ring_is_empty(&u->task_for_render_ring) ||
       __atomic_load_n(&u->task_act, __ATOMIC_ACQUIRE) != NULL) {
        return true;
    }
    uint32_t batch_id = __atomic_load_n(&u->task_gpu_queue.batch_id, __ATOMIC_ACQUIRE);
    if(layer->all_tasks_added || batch_id == 0 || completed_batch == 0) {
        return false;
    }

    bool finished = false;
    artvg_batch_completed(u->vg, batch_id, completed_batch, &finished);
    return !finished;
}

typedef struct artvg_task_gpu_queue_node_t {
    struct artvg_task_gpu_queue_node_t *next;
    lv_draw_task_t *task;
    uint32_t batch_id;
} artvg_task_gpu_queue_node_t;

static bool artvg_task_gpu_queue_is_tail(const artvg_task_gpu_queue_node_t *node)
{
    return __atomic_load_n(&node->next, __ATOMIC_ACQUIRE) == NULL;
}

static bool artvg_task_gpu_queue_is_idle(artvg_task_gpu_queue_t *task_gpu_queue)
{
    return __atomic_load_n(&task_gpu_queue->head, __ATOMIC_ACQUIRE) ==
           __atomic_load_n(&task_gpu_queue->tail, __ATOMIC_ACQUIRE);
}

static bool artvg_task_gpu_queue_append(artvg_task_gpu_queue_t *task_gpu_queue, lv_draw_task_t *task, uint32_t batch_id)
{
    artvg_task_gpu_queue_node_t *node = lv_malloc_zeroed(sizeof(artvg_task_gpu_queue_node_t));
    if(node == NULL) {
        return false;
    }

    node->task = task;
    node->batch_id = batch_id;

    artvg_task_gpu_queue_node_t *tail = task_gpu_queue->tail;
    if(tail == NULL) {
        __atomic_store_n(&task_gpu_queue->head, node, __ATOMIC_RELEASE);
    }
    else {
        __atomic_store_n(&tail->next, node, __ATOMIC_RELEASE);
    }
    task_gpu_queue->tail = node;

    __atomic_store_n(&task_gpu_queue->batch_id, batch_id, __ATOMIC_RELEASE);
    return true;
}

static void artvg_task_gpu_queue_reap(artvg_task_gpu_queue_t *task_gpu_queue, artvg_t *vg, uint32_t completed_batch)
{
    artvg_task_gpu_queue_node_t *node = __atomic_load_n(&task_gpu_queue->head, __ATOMIC_ACQUIRE);
    if(node == NULL) {
        return;
    }

    while(!artvg_task_gpu_queue_is_tail(node)) {
        bool finished = false;
        artvg_batch_completed(vg, node->batch_id, completed_batch, &finished);
        if(!finished) {
            return;
        }

        node->task->state = LV_DRAW_TASK_STATE_FINISHED;

        artvg_task_gpu_queue_node_t *next = __atomic_load_n(&node->next, __ATOMIC_ACQUIRE);
        __atomic_store_n(&task_gpu_queue->head, next, __ATOMIC_RELEASE);
        lv_free(node);
        node = next;
    }
}

static void artvg_task_gpu_queue_retire(artvg_task_gpu_queue_t *task_gpu_queue)
{
    artvg_task_gpu_queue_node_t *node = __atomic_exchange_n(&task_gpu_queue->head, NULL, __ATOMIC_ACQ_REL);
    task_gpu_queue->tail = NULL;
    __atomic_store_n(&task_gpu_queue->batch_id, 0, __ATOMIC_RELEASE);

    while(node != NULL) {
        artvg_task_gpu_queue_node_t *next = __atomic_load_n(&node->next, __ATOMIC_ACQUIRE);
        node->task->state = LV_DRAW_TASK_STATE_FINISHED;
        lv_free(node);
        node = next;
    }
}

static int32_t artvg_wait_and_release(lv_draw_unit_t *draw_unit)
{
    lv_draw_artvg_unit_t *u = (lv_draw_artvg_unit_t *)draw_unit;

    if(!artvg_task_for_render_ring_is_empty(&u->task_for_render_ring)) {
        return 0;
    }
    if(__atomic_load_n(&u->task_act, __ATOMIC_ACQUIRE)) {
        return 0;
    }

    artvg_release_all(u);
    return 0;
}
#endif /* LV_ARTVG_ASYNC */

#endif
