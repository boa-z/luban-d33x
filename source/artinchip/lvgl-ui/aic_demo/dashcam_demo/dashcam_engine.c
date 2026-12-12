/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>
#include "dashcam_engine.h"

struct dashcam_engine {
    lv_obj_t *recorder_obj;
    struct dashcam_config config;
    dashcam_state_t state;
    dashcam_event_cb event_cb;
    void *event_user_data;
    time_t record_start_time;
    char current_file[256];
};

/*
 * Every state change goes through here so the legal transitions live in one
 * place.  A same-state transition is a no-op.
 */
static int engine_set_state(struct dashcam_engine *e, dashcam_state_t next)
{
    dashcam_state_t prev;
    int allowed = 1;

    if (!e)
        return -1;

    prev = e->state;
    if (prev == next)
        return 0;

    switch (next) {
    case DASHCAM_STATE_IDLE:
        /* only the state a freshly created engine starts in */
        allowed = 0;
        break;
    case DASHCAM_STATE_PREVIEW:
        allowed = (prev == DASHCAM_STATE_IDLE ||
                   prev == DASHCAM_STATE_STOPPED ||
                   prev == DASHCAM_STATE_ERROR);
        break;
    case DASHCAM_STATE_RECORDING:
        allowed = (prev == DASHCAM_STATE_PREVIEW);
        break;
    case DASHCAM_STATE_STOPPED:
        allowed = (prev == DASHCAM_STATE_RECORDING);
        break;
    case DASHCAM_STATE_ERROR:
        allowed = 1;
        break;
    default:
        allowed = 0;
        break;
    }

    if (!allowed) {
        LV_LOG_WARN("dashcam: invalid state transition %d -> %d",
                    (int)prev, (int)next);
        return -1;
    }

    e->state = next;
    return 0;
}

static s32 engine_recorder_event_cb(void *app_data, s32 event, s32 d1, s32 d2)
{
    struct dashcam_engine *e = (struct dashcam_engine *)app_data;

    switch (event) {
    case AIC_RECORDER_EVENT_NEED_NEXT_FILE:
        e->record_start_time = time(NULL);
        break;
    case AIC_RECORDER_EVENT_COMPLETE:
        (void)engine_set_state(e, DASHCAM_STATE_STOPPED);
        break;
    case AIC_RECORDER_EVENT_NO_SPACE:
        break;
    case AIC_RECORDER_EVENT_RELEASE_VIDEO_FRAME:
        break;
    default:
        break;
    }

    if (e->event_cb)
        e->event_cb(event, NULL, e->event_user_data);

    return 0;
}

struct dashcam_engine *dashcam_engine_create(void)
{
    struct dashcam_engine *e = calloc(1, sizeof(*e));
    if (e)
        engine_set_state(e, DASHCAM_STATE_IDLE);
    return e;
}

void dashcam_engine_destroy(struct dashcam_engine *e)
{
    if (!e)
        return;
    if (e->state == DASHCAM_STATE_RECORDING)
        dashcam_engine_stop_recording(e);
    if (e->recorder_obj)
        lv_obj_del(e->recorder_obj);
    free(e);
}

int dashcam_engine_init(struct dashcam_engine *e, struct dashcam_config *cfg)
{
    if (!e || !cfg)
        return -1;

    memcpy(&e->config, cfg, sizeof(*cfg));

    /* create recorder */
    e->recorder_obj = lv_aic_recorder_create(lv_scr_act());
    if (!e->recorder_obj)
        return -1;

    lv_aic_recorder_config_t rcfg;
    memset(&rcfg, 0, sizeof(rcfg));
    strncpy(rcfg.storage_path, cfg->storage_path, 255);
    rcfg.dev_num = cfg->cam_num;   /* record every camera the preview captures */
    rcfg.file_duration = cfg->file_duration ? cfg->file_duration : 60;
    rcfg.file_num = cfg->file_num;
    rcfg.codec_type = cfg->video_codec;
    rcfg.video_width = cfg->video_width;
    rcfg.video_height = cfg->video_height;
    rcfg.video_bitrate = cfg->video_bitrate;
    rcfg.video_framerate = cfg->video_framerate;
    rcfg.qfactor = cfg->qfactor ? cfg->qfactor : 80;
    rcfg.audio_enable = cfg->audio_enable;
    rcfg.in_pix_fomat = cfg->vin_type ? MPP_FMT_NV16 : MPP_FMT_NV12;

    if (lv_aic_recorder_init(e->recorder_obj, &rcfg) != LV_RES_OK) {
        lv_obj_del(e->recorder_obj);
        e->recorder_obj = NULL;
        return -1;
    }

    lv_aic_recorder_set_event_callback(e->recorder_obj, engine_recorder_event_cb, e);
    if (engine_set_state(e, DASHCAM_STATE_PREVIEW) != 0)
        return -1;
    return 0;
}

int dashcam_engine_start_recording(struct dashcam_engine *e)
{
    if (!e || e->state != DASHCAM_STATE_PREVIEW)
        return -1;

    lv_aic_recorder_set_cmd(e->recorder_obj, LV_AIC_RECORDER_CMD_START_RECORD, NULL);
    if (engine_set_state(e, DASHCAM_STATE_RECORDING) != 0)
        return -1;
    e->record_start_time = time(NULL);

    const char *f = lv_aic_recorder_get_current_file(e->recorder_obj);
    if (f) {
        strncpy(e->current_file, f, 255);
        e->current_file[255] = '\0';
    }
    return 0;
}

int dashcam_engine_stop_recording(struct dashcam_engine *e)
{
    if (!e || e->state != DASHCAM_STATE_RECORDING)
        return -1;

    lv_aic_recorder_set_cmd(e->recorder_obj, LV_AIC_RECORDER_CMD_STOP_RECORD, NULL);
    if (engine_set_state(e, DASHCAM_STATE_STOPPED) != 0)
        return -1;
    return 0;
}

int dashcam_engine_reinit_recorder(struct dashcam_engine *e,
				    struct dashcam_config *config)
{
    lv_aic_recorder_config_t rcfg;
    dashcam_state_t prev_state;

    if (!e || !e->recorder_obj || !config)
        return -1;

    prev_state = e->state;

    /* stop if recording */
    if (prev_state == DASHCAM_STATE_RECORDING &&
        dashcam_engine_stop_recording(e) != 0)
        return -1;

    /* apply new config */
    memcpy(&e->config, config, sizeof(*config));

    memset(&rcfg, 0, sizeof(rcfg));
    strncpy(rcfg.storage_path, e->config.storage_path, 255);
    rcfg.dev_num = e->config.cam_num;
    rcfg.file_duration = e->config.file_duration ? e->config.file_duration : 60;
    rcfg.file_num = e->config.file_num;
    rcfg.codec_type = e->config.video_codec;
    rcfg.video_width = e->config.video_width;
    rcfg.video_height = e->config.video_height;
    rcfg.video_bitrate = e->config.video_bitrate;
    rcfg.video_framerate = e->config.video_framerate;
    rcfg.qfactor = e->config.qfactor ? e->config.qfactor : 80;
    rcfg.audio_enable = e->config.audio_enable;

    /* reinit native recorder in-place, LVGL object stays alive */
    if (lv_aic_recorder_reinit(e->recorder_obj, &rcfg) != LV_RES_OK) {
        engine_set_state(e, DASHCAM_STATE_ERROR);
        return -1;
    }

    lv_aic_recorder_set_event_callback(e->recorder_obj, engine_recorder_event_cb, e);

    /*
     * stop_recording() left the engine in STOPPED, but
     * dashcam_engine_start_recording() only accepts PREVIEW.  Move back
     * through PREVIEW explicitly and propagate a failure instead of
     * returning success with recording silently off.
     */
    if (prev_state == DASHCAM_STATE_RECORDING) {
        if (engine_set_state(e, DASHCAM_STATE_PREVIEW) != 0 ||
            dashcam_engine_start_recording(e) != 0) {
            engine_set_state(e, DASHCAM_STATE_ERROR);
            return -1;
        }
    } else if (prev_state == DASHCAM_STATE_STOPPED) {
        /* the freshly reinit'ed recorder is ready to preview again */
        engine_set_state(e, DASHCAM_STATE_PREVIEW);
    } else {
        /*
         * PREVIEW stays PREVIEW.  Do not silently rewrite IDLE/ERROR to
         * PREVIEW: that would hide the state the caller came in with.
         */
        engine_set_state(e, prev_state);
    }

    return 0;
}

dashcam_state_t dashcam_engine_get_state(struct dashcam_engine *e)
{
    return e ? e->state : DASHCAM_STATE_ERROR;
}

int dashcam_engine_get_record_time(struct dashcam_engine *e)
{
    if (!e || e->state != DASHCAM_STATE_RECORDING)
        return 0;
    return (int)(time(NULL) - e->record_start_time);
}

const char *dashcam_engine_get_current_file(struct dashcam_engine *e)
{
    return e ? e->current_file : NULL;
}

lv_obj_t *dashcam_engine_get_recorder(struct dashcam_engine *e)
{
    return e ? e->recorder_obj : NULL;
}

int dashcam_engine_get_record_count(struct dashcam_engine *e)
{
    if (!e || !e->recorder_obj)
        return 0;
    int count = 0;
    lv_aic_recorder_set_cmd(e->recorder_obj, LV_AIC_RECORDER_CMD_GET_RECORD_COUNT, &count);
    return count;
}

int dashcam_engine_get_record_list(struct dashcam_engine *e, struct aic_recorder_record *list,
                                   int max)
{
    if (!e || !e->recorder_obj || !list)
        return 0;

    lv_aic_recorder_query_t q = {0};
    int count = 0;

    q.max = max;
    q.records = list;
    lv_aic_recorder_set_cmd(e->recorder_obj, LV_AIC_RECORDER_CMD_GET_RECORD_COUNT, &count);
    q.count = count;
    lv_aic_recorder_set_cmd(e->recorder_obj, LV_AIC_RECORDER_CMD_GET_RECORD_LIST, &q);
    return q.count;
}

int dashcam_engine_get_record_by_date(struct dashcam_engine *e, int y, int m, int d,
                                      struct aic_recorder_record *list, int max, int chn_id)
{
    if (!e || !e->recorder_obj || !list)
        return 0;

    lv_aic_recorder_query_t q = {0};
    char date[16] = {0};

    snprintf(date, sizeof(date), "%04d-%02d-%02d", y, m, d);
    q.max = max;
    q.records = list;
    q.date = date;
    q.chn_id = chn_id;
    lv_aic_recorder_set_cmd(e->recorder_obj, LV_AIC_RECORDER_CMD_GET_RECORD_COUNT_BY_DATE, &q);
    lv_aic_recorder_set_cmd(e->recorder_obj, LV_AIC_RECORDER_CMD_GET_RECORD_BY_DATE, &q);

    LV_LOG_INFO("search date:%s, count:%d.", date, q.count);
    return q.count;
}

int dashcam_engine_get_locked_list(struct dashcam_engine *e, struct aic_recorder_record *list,
                                   int max, int chn_id)
{
    if (!e || !e->recorder_obj || !list)
        return 0;

    lv_aic_recorder_query_t q = {0};

    q.max = max;
    q.records = list;
    q.chn_id = chn_id;
    lv_aic_recorder_set_cmd(e->recorder_obj, LV_AIC_RECORDER_CMD_GET_LOCKED_LIST, &q);

    LV_LOG_INFO("locked list, chn:%d count:%d.", chn_id, q.count);
    return q.count;
}

int dashcam_engine_set_lock(struct dashcam_engine *e, int lock)
{
    int locked;

    if (!e || !e->recorder_obj)
        return -1;

    locked = lock ? 1 : 0;
    lv_aic_recorder_set_cmd(e->recorder_obj, LV_AIC_RECORDER_CMD_SET_LOCK, &locked);

    LV_LOG_USER("set lock %d", locked);
    return 0;
}

int dashcam_engine_set_lock_file(struct dashcam_engine *e, const char *file_path, int lock)
{
    struct aic_recorder_lock_file lf;

    if (!e || !e->recorder_obj || !file_path || file_path[0] == '\0')
        return -1;

    lf.file_path = file_path;
    lf.locked = lock ? 1 : 0;
    lv_aic_recorder_set_cmd(e->recorder_obj, LV_AIC_RECORDER_CMD_SET_LOCK_FILE, &lf);

    LV_LOG_USER("set lock %d: %s", lf.locked, file_path);
    return 0;
}

int dashcam_engine_get_picture_by_date(struct dashcam_engine *e, int y, int m, int d,
                                       struct aic_recorder_picture *list, int max, int chn_id)
{
    if (!e || !e->recorder_obj || !list)
        return 0;

    lv_aic_recorder_query_t q = {0};
    char date[16] = {0};

    snprintf(date, sizeof(date), "%04d-%02d-%02d", y, m, d);
    q.max = max;
    q.pictures = list;
    q.date = date;
    q.chn_id = chn_id;
    lv_aic_recorder_set_cmd(e->recorder_obj, LV_AIC_RECORDER_CMD_GET_PICTURE_COUNT_BY_DATE, &q);
    lv_aic_recorder_set_cmd(e->recorder_obj, LV_AIC_RECORDER_CMD_GET_PICTURE_BY_DATE, &q);

    LV_LOG_INFO("picture date:%s, count:%d.", date, q.count);
    return q.count;
}

void dashcam_engine_set_callback(struct dashcam_engine *e, dashcam_event_cb cb, void *ud)
{
    if (e) {
        e->event_cb = cb;
        e->event_user_data = ud;
    }
}
