/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <jun.ma@artinchip.com>
 *  Desc: video_render interface
 */

#ifndef __AIC_RENDER_H__
#define __AIC_RENDER_H__

#include "mpp_dec_type.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

typedef enum {
	AIC_RENDER_CMD_DELAY_COMMIT,
	/* Pin this render's plane to specific DE layer(s).
	 * bitmask: 0 = auto, otherwise bit i allows hardware layer i.*/
	AIC_RENDER_CMD_HW_LAYER_MASK,
} aic_render_cmd_type_t;

struct aic_video_render {
	s32 (*init)(struct aic_video_render *render, s32 layer_id, s32 dev_id);
	s32 (*destroy)(struct aic_video_render *render);
	s32 (*rend)(struct aic_video_render *render, struct mpp_frame *frame_info);
	s32 (*get_screen_size)(struct aic_video_render *render, struct mpp_size *size);
	s32 (*set_dis_rect)(struct aic_video_render *render, struct mpp_rect *rect);
	s32 (*get_dis_rect)(struct aic_video_render *render, struct mpp_rect *rect);
	s32 (*set_on_off)(struct aic_video_render *render, s32 on_off);
	s32 (*get_on_off)(struct aic_video_render *render, s32 *on_off);
	s32 (*rend_last_frame)(struct aic_video_render *render, s32 enable);
	s32 (*control)(struct aic_video_render *render, aic_render_cmd_type_t cmd, void *param);
};


#define aic_video_render_init(render, layer_id, dev_id)        \
	((render) && ((struct aic_video_render *)(render))->init ? \
	 ((struct aic_video_render *)(render))->init(render, layer_id, dev_id) : -1)

#define aic_video_render_destroy(render)                       \
	((render) && ((struct aic_video_render *)(render))->destroy ? \
	 ((struct aic_video_render *)(render))->destroy(render) : -1)

#define aic_video_render_rend(render, frame_info)              \
	((render) && ((struct aic_video_render *)(render))->rend ? \
	 ((struct aic_video_render *)(render))->rend(render, frame_info) : -1)

#define aic_video_render_get_screen_size(render, size)         \
	((render) && ((struct aic_video_render *)(render))->get_screen_size ? \
	 ((struct aic_video_render *)(render))->get_screen_size(render, size) : -1)

#define aic_video_render_set_dis_rect(render, rect)            \
	((render) && ((struct aic_video_render *)(render))->set_dis_rect ? \
	 ((struct aic_video_render *)(render))->set_dis_rect(render, rect) : -1)

#define aic_video_render_get_dis_rect(render, rect)            \
	((render) && ((struct aic_video_render *)(render))->get_dis_rect ? \
	 ((struct aic_video_render *)(render))->get_dis_rect(render, rect) : -1)

#define aic_video_render_set_on_off(render, on_off)            \
	((render) && ((struct aic_video_render *)(render))->set_on_off ? \
	 ((struct aic_video_render *)(render))->set_on_off(render, on_off) : -1)


#define aic_video_render_get_on_off(render, on_off)            \
	((render) && ((struct aic_video_render *)(render))->get_on_off ? \
	 ((struct aic_video_render *)(render))->get_on_off(render, on_off) : -1)

#define aic_video_render_rend_last_frame(render, enable)       \
	((render) && ((struct aic_video_render *)(render))->rend_last_frame ? \
	 ((struct aic_video_render *)(render))->rend_last_frame(render, enable) : -1)

#define aic_video_render_control(render, cmd, params)          \
	((render) && ((struct aic_video_render *)(render))->control ? \
	 ((struct aic_video_render *)(render))->control(render, cmd, params) : -1)

s32 aic_video_render_create(struct aic_video_render **render);

#ifdef __cplusplus
}
#endif /* End of #ifdef __cplusplus */


#endif
