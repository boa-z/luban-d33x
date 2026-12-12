/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <jun.ma@artinchip.com>
 *  Desc: aic_player
 */

#include <string.h>
#include <malloc.h>
#include <stddef.h>
#include <stdlib.h>
#include <stdlib.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <pthread.h>

#include "mm_core.h"
#include "mpp_dec_type.h"
#include "mpp_log.h"
#include "mpp_mem.h"
#include "mpp_dec_type.h"
#include "aic_parser.h"
#include "aic_player.h"

#define AIC_PLAYER_STATE_IDLE                          0
#define AIC_PLAYER_STATE_INITIALIZED                   1
#define AIC_PLAYER_STATE_PREPARING                     2
#define AIC_PLAYER_STATE_PREPARED                      3
#define AIC_PLAYER_STATE_STARTED                       4
#define AIC_PLAYER_STATE_PLAYING                       5
#define AIC_PLAYER_STATE_PAUSED                        6
#define AIC_PLAYER_STATE_STOPPED                       7
#define AIC_PLAYER_STATE_PLAYBACK_COMPLETED            8

#define AIC_VIDEO 0x01
#define AIC_AUDIO 0x02

#define AIC_PLAYER_PREPARE_FORMAT_DETECTING 0
#define AIC_PLAYER_PREPARE_FORMAT_DETECTED 1
#define AIC_PLAYER_PREPARE_FORMAT_NOT_DETECTED 2

struct aic_player {
    event_handler event_handle;
    void* app_data;
    pthread_mutex_t event_lock;
    mm_handle demuxer_handle;
    mm_handle vdecoder_handle;
    mm_handle adecoder_handle;
    mm_handle video_render_handle;
    mm_handle audio_render_handle;
    mm_handle clock_handle;
    s32 format_detected;//0-dectecting , 1-dectected ,2- not_detected
    struct aic_parser_av_media_info media_info;
    u32 video_audio_end_mask;
    u32 video_audio_seek_mask;
    int state;
    struct mpp_rect disp_rect;
    u32 sync_flag;
    pthread_t threadId;
    s32 thread_runing;
    mm_param_content_uri * uri_param;
    s64 video_pts;
    s64 audio_pts;
    s32 volume;
    s32 rotation_angle;
    s8 mute;
    s8 seeking;
    s8 video_render_keep_last_frame;
    s8 current_track_id;
    s8 is_network_stream;
    s32 err_log_en;
};


/*
 * A component only moves to the requested state once its own thread has
 * processed the command, and it keeps the old state when that transition
 * fails (mm_vdec_state_change_to_idle() returns early if the decoder cannot be
 * created or initialised), so waiting without a bound hangs the caller for
 * good: pause and stop would never return.
 */
#define WAIT_STATE_TIMEOUT_MS   30000

#define  wait_state(\
        h_component,\
        des_state)\
         {\
            MM_STATE_TYPE state = MM_STATE_INVALID;\
            int waited = 0;\
            while(1) {\
                if (mm_get_state(h_component, &state) != MM_ERROR_NONE) {\
                    loge("wait_state: get_state failed");\
                    break;\
                }\
                if (state == des_state) {\
                    break;\
                } else if (waited >= WAIT_STATE_TIMEOUT_MS) {\
                    loge("wait_state: wait for state %d timeout, now %d",\
                         des_state, state);\
                    break;\
                } else {\
                    usleep(1000);\
                    waited++;\
                }\
            }\
        }                /* Macro End */

#define _CLOCK_COMPONENT_

/* Name of the component an event came from, for the error log below.
   The handles stay NULL until the matching component is created, so
   h_component has to be checked before comparing. */
static const char *aic_player_comp_name(struct aic_player *player, mm_handle h_component)
{
    if (h_component == NULL)
        return "unknown";

    if (h_component == player->demuxer_handle)
        return "demuxer";
    if (h_component == player->vdecoder_handle)
        return "vdec";
    if (h_component == player->adecoder_handle)
        return "adec";
    if (h_component == player->video_render_handle)
        return "vrender";
    if (h_component == player->audio_render_handle)
        return "arender";
    if (h_component == player->clock_handle)
        return "clock";

    return "unknown";
}

static s32 component_event_handler (
    mm_handle h_component,
    void* p_app_data,
    MM_EVENT_TYPE event,
    u32 data1,
    u32 data2,
    void* p_event_data)
{
    s32 error = MM_ERROR_NONE;
    struct aic_player *player = (struct aic_player *)p_app_data;
    event_handler cb = NULL;
    void *cb_data = NULL;
    s32 notify_event = -1;
    u32 notify_data1 = 0;
    u32 notify_data2 = 0;

    if (player == NULL)
        return MM_ERROR_NULL_POINTER;

    pthread_mutex_lock(&player->event_lock);

    switch((s32)event) {
        case MM_EVENT_CMD_COMPLETE:
            break;
        case MM_EVENT_BUFFER_FLAG:
            if (player->media_info.has_video) {
                if (player->video_render_handle == h_component) {
                    player->video_audio_end_mask &= ~AIC_VIDEO;
                    logd("rececive video_render_end,video_audio_end_mask:%d!!!\n", player->video_audio_end_mask);
                    if (player->video_audio_end_mask == 0) {
                        player->state = AIC_PLAYER_STATE_PLAYBACK_COMPLETED;
                        notify_event = AIC_PLAYER_EVENT_PLAY_END;
                    }
                }
            }
            if (player->media_info.has_audio) {
                if (player->audio_render_handle == h_component) {
                    player->video_audio_end_mask &= ~AIC_AUDIO;
                    logd("rececive audio_render_handle,video_audio_end_mask:%d!!!\n", player->video_audio_end_mask);
                    if (player->video_audio_end_mask == 0) {
                        player->state = AIC_PLAYER_STATE_PLAYBACK_COMPLETED;
                        notify_event = AIC_PLAYER_EVENT_PLAY_END;
                    }
                }
            }

            break;
        case MM_EVENT_PORT_FORMAT_DETECTED:
            logd("MM_EVENT_PORT_FORMAT_DETECTED\n");
            memcpy(&player->media_info,p_event_data,sizeof(struct aic_parser_av_media_info));
            player->format_detected = AIC_PLAYER_PREPARE_FORMAT_DETECTED;
            break;
        case MM_EVENT_ERROR:
            if (player->err_log_en) {
                loge("component error: %s, %s(%d)\n",
                     aic_player_comp_name(player, h_component),
                     mm_error_to_str((MM_ERROR_TYPE)data1), data1);
            }
            if (data1 == MM_ERROR_FORMAT_NOT_DETECTED) {
                player->format_detected = AIC_PLAYER_PREPARE_FORMAT_NOT_DETECTED;
            } else if (data1 == MM_ERROR_MB_ERRORS_IN_FRAME || data1 == MM_ERROR_INSUFFICIENT_RESOURCES) {
                player->state = AIC_PLAYER_STATE_PLAYBACK_COMPLETED;
                notify_event = AIC_PLAYER_EVENT_ERROR;
                notify_data1 = data1;
                logd("play end with fatal error!\n");
            }
            break;
        case MM_EVENT_VIDEO_RENDER_PTS:
            player->video_pts = data1;
            player->video_pts = (player->video_pts << (sizeof(u32)*8));
            player->video_pts |= data2;
            //loge("video_pts:%lld\n",video_pts);
            notify_event = AIC_PLAYER_EVENT_VIDEO_FRAME;
            notify_data1 = data1;
            notify_data2 = data2;
            break;
        case MM_EVENT_AUDIO_RENDER_PTS:
            player->audio_pts = data1;
            player->audio_pts = (player->audio_pts << (sizeof(u32)*8));
            player->audio_pts |= data2;
            notify_event = AIC_PLAYER_EVENT_PLAY_TIME;
            notify_data1 = data1;
            notify_data2 = data2;
            break;
        case MM_EVENT_VIDEO_RENDER_FIRST_FRAME:
        case MM_EVENT_AUDIO_RENDER_FIRST_FRAME:
            if (player->media_info.has_video) {
                if (player->video_render_handle == h_component) {
                    logd("first video frame come!!!\n");
                    player->video_audio_seek_mask &= ~AIC_VIDEO;
                    if (player->video_audio_seek_mask == 0) {
                        player->seeking = 0;
                    }
                }
            }
            if (player->media_info.has_audio) {
                if (player->audio_render_handle == h_component) {
                    logd("first audio  frame come!!!\n");
                    player->video_audio_seek_mask &= ~AIC_AUDIO;
                    if (player->video_audio_seek_mask == 0) {
                        player->seeking = 0;
                    }
                }
            }
            break;
        default:
            break;
    }

    cb = player->event_handle;
    cb_data = player->app_data;
    pthread_mutex_unlock(&player->event_lock);

    if (cb && notify_event >= 0)
        cb(cb_data, notify_event, notify_data1, notify_data2);

    return error;
}


mm_callback component_event_callbacks = {
    .event_handler    = component_event_handler
};

struct aic_player* aic_player_create(char *uri)
{
    struct aic_player *player = NULL;
    s32 event_lock_inited = 0;
    s32 error, size;

    error = mm_init();
    if (error != MM_ERROR_NONE) {
        loge("mm_init error!!!\n");
        return NULL;
    }

    player = mpp_alloc(sizeof(struct aic_player));
    if (player == NULL) {
        loge("mpp_alloc aic_player error\n");
        goto _exit;
    }
    memset(player, 0x00, sizeof(struct aic_player));

    if (pthread_mutex_init(&player->event_lock, NULL) != 0) {
        loge("init player event lock failed\n");
        goto _exit;
    }
    event_lock_inited = 1;

    size = sizeof(mm_param_content_uri) + MM_MAX_STRINGNAME_SIZE;
    player->uri_param = (mm_param_content_uri *)mpp_alloc(size);
    if (player->uri_param == NULL) {
        loge("mpp_alloc aic_player error\n");
        goto _exit;
    }

    if (uri != NULL) {
        if (aic_player_set_uri(player, uri)) {
            loge("aic_player_set_uri error!!!\n");
            goto _exit;
        }
    } else {
        player->state = AIC_PLAYER_STATE_IDLE;
    }

    if (MM_ERROR_NONE != mm_get_handle(&player->demuxer_handle,
        MM_COMPONENT_DEMUXER_NAME, player, &component_event_callbacks)) {
        loge("unable to get demuxer handle.\n");
        goto _exit;
    }

    return player;

_exit:
    if (player) {
        if (player->uri_param) {
            mpp_free(player->uri_param);
            player->uri_param = NULL;
        }
        if (event_lock_inited)
            pthread_mutex_destroy(&player->event_lock);
        mpp_free(player);
    }

    mm_deinit();
    return NULL;
}

s32 aic_player_set_uri(struct aic_player *player,char *uri)
{
    int uri_len;

    if (uri == NULL) {
        loge("param  error\n");
        return -1;
    }
    if (player->uri_param  == NULL) {
        loge("player->uri_param=NULL\n");
        return -1;
    }
    uri_len = strlen(uri);
    if (uri_len > MM_MAX_STRINGNAME_SIZE - 1) {
        loge("path too long\n");
        return -1;
    }
    memset(player->uri_param->content_uri, 0x00, MM_MAX_STRINGNAME_SIZE);
    player->uri_param->size = sizeof(mm_param_content_uri) + uri_len;
    /* uri_len <= MM_MAX_STRINGNAME_SIZE - 1 and the buffer is zeroed above,
     * so the copy is already nul terminated */
    memcpy(player->uri_param->content_uri, uri, uri_len);
    player->state = AIC_PLAYER_STATE_INITIALIZED;

    player->is_network_stream = 0;
    if (strncmp(uri, "http://", 7) == 0 ||
        strncmp(uri, "https://", 8) == 0 ||
        strncmp(uri, "rtsp://", 7) == 0 ||
        strncmp(uri, "rtmp://", 7) == 0 ||
        strncmp(uri, "udp://", 6) == 0) {
        player->is_network_stream = 1;
    }
    return 0;
}

static void* player_index_param_content_uri_thread(void *pThreadData)
{
    struct aic_player *player = (struct aic_player *)pThreadData;
    player->format_detected = AIC_PLAYER_PREPARE_FORMAT_DETECTING;
    player->state = AIC_PLAYER_STATE_PREPARING;
    /*mm_set_parameter is blocking*/
    player->thread_runing = 1;
    mm_set_parameter(player->demuxer_handle, MM_INDEX_PARAM_CONTENT_URI, player->uri_param);
    if (player->format_detected != AIC_PLAYER_PREPARE_FORMAT_DETECTED) {
         player->event_handle(player->app_data, AIC_PLAYER_EVENT_DEMUXER_FORMAT_NOT_DETECTED, 0, 0);
        return (void*)-1;
    } else {
        player->state = AIC_PLAYER_STATE_PREPARED;
        player->event_handle(player->app_data, AIC_PLAYER_EVENT_DEMUXER_FORMAT_DETECTED, 0, 0);
    }
    player->thread_runing = 0;
    return (void*)0;
}

s32 aic_player_prepare_async(struct aic_player *player)
{
    int ret = 0;
    if (player->state == AIC_PLAYER_STATE_PREPARING) {
        logw("player->state hase been in AIC_PLAYER_STATE_PREPARING \n");
        return 0;
    }
    if (NULL == player->demuxer_handle) {
        loge("player->demuxer_handle has not been created \n");
        return -1;
    }

    player->sync_flag = AIC_PLAYER_PREPARE_ASYNC;

    ret = pthread_create(&player->threadId, NULL, player_index_param_content_uri_thread, player);
    if (ret) {
        loge("pthread_create fail!");
        return -1;
    }

    return 0;
}

s32 aic_player_prepare_sync(struct aic_player *player)
{
    s32 error = MM_ERROR_NONE;
    if (player->state != AIC_PLAYER_STATE_INITIALIZED) {
        loge("player->state is not  in AIC_PLAYER_STATE_INITIALIZED,plaese set uri!!!\n");
        return -1;
    }

    if (NULL == player->demuxer_handle) {
        loge("player->demuxer_handle has not been created \n");
        return -1;
    }

    player->sync_flag = AIC_PLAYER_PREPARE_SYNC;
    player->format_detected = AIC_PLAYER_PREPARE_FORMAT_DETECTING;
    /*mm_set_parameter is blocking*/
    error = mm_set_parameter(player->demuxer_handle, MM_INDEX_PARAM_CONTENT_URI, player->uri_param);
    if ((error != MM_ERROR_NONE) || (player->format_detected != AIC_PLAYER_PREPARE_FORMAT_DETECTED)) {
        return -1;
    } else {
        player->state = AIC_PLAYER_STATE_PREPARED;
    }

    return 0;
}

s32 aic_player_start_video(struct aic_player *player)
{
    mm_video_param_port_format video_port_format;

    if (player->media_info.has_video) {
        video_port_format.port_index = DEMUX_PORT_VIDEO_INDEX;
        video_port_format.index = 0;
        if (MM_ERROR_NONE != mm_get_parameter(player->demuxer_handle,
                                              MM_INDEX_PARAM_VIDEO_PORT_FORMAT,
                                              &video_port_format)) {
            loge("mm_get_parameter Error!!!!.\n");
            return MM_ERROR_INSUFFICIENT_RESOURCES;
        }

        if (player->vdecoder_handle) {
            loge("please call aic_player_stop,free(vdecoder_handle)\n");
            return MM_ERROR_INSUFFICIENT_RESOURCES;
        }

        if (MM_ERROR_NONE != mm_get_handle(&player->vdecoder_handle,
                                           MM_COMPONENT_VDEC_NAME, player,
                                           &component_event_callbacks)) {
            loge("unable to get vdecoder_handle handle.\n");
            return MM_ERROR_INSUFFICIENT_RESOURCES;
        }

        video_port_format.pixel_format = MPP_FMT_NV12;

        video_port_format.port_index = VDEC_PORT_IN_INDEX;

        if (MM_ERROR_NONE != mm_set_parameter(player->vdecoder_handle,
                                              MM_INDEX_PARAM_VIDEO_PORT_FORMAT,
                                              &video_port_format)) {
            mm_param_skip_track skip_track;
            skip_track.port_index = DEMUX_PORT_VIDEO_INDEX;
            mm_set_parameter(player->demuxer_handle,
                             MM_INDEX_VENDOR_DEMUXER_SKIP_TRACK, &skip_track);
            mm_free_handle(player->vdecoder_handle);
            player->vdecoder_handle = NULL;
            player->media_info.has_video = 0;
            return MM_ERROR_BAD_PARAMETER;
        }

        if (player->video_render_handle) {
            loge("please call aic_player_stop,free(vdecoder_handle)\n");
            return MM_ERROR_INSUFFICIENT_RESOURCES;
        }

        if (MM_ERROR_NONE != mm_get_handle(&player->video_render_handle,
                                           MM_COMPONENT_VIDEO_RENDER_NAME,
                                           player,
                                           &component_event_callbacks)) {
            loge("unable to get video_render_handle handle.\n");
            return MM_ERROR_INSUFFICIENT_RESOURCES;
        }

        if (MM_ERROR_NONE != mm_set_config(player->video_render_handle,
                                           MM_INDEX_VENDOR_VIDEO_RENDER_INIT,
                                           NULL)) {
            loge("mm_set_config Error!!!!.\n");
            return MM_ERROR_INSUFFICIENT_RESOURCES;
        }
        if (player->is_network_stream) {
            if (MM_ERROR_NONE != mm_set_config(player->video_render_handle,
                                               MM_INDEX_CONFIG_BYPASS_TIME_SYNC,
                                               NULL)) {
                loge("mm_set_config bypass time sync Error!!!!.\n");
                return MM_ERROR_INSUFFICIENT_RESOURCES;
            }
        }

        if (player->disp_rect.width != 0 && player->disp_rect.height != 0) {
            aic_player_set_disp_rect(player, &player->disp_rect);
        }
        if (player->rotation_angle != MPP_ROTATION_0) {
            aic_player_set_rotation(player, player->rotation_angle);
        }

        if (MM_ERROR_NONE !=
            mm_set_bind(player->demuxer_handle, DEMUX_PORT_VIDEO_INDEX,
                        player->vdecoder_handle, VDEC_PORT_IN_INDEX)) {
            loge("mm_set_bind error.\n");
            return MM_ERROR_INSUFFICIENT_RESOURCES;
        }

        if (MM_ERROR_NONE != mm_set_bind(player->vdecoder_handle,
                                         VDEC_PORT_OUT_INDEX,
                                         player->video_render_handle,
                                         VIDEO_RENDER_PORT_IN_VIDEO_INDEX)) {
            loge("mm_set_bind error.\n");
            return MM_ERROR_INSUFFICIENT_RESOURCES;
        }

        player->video_audio_end_mask |= AIC_VIDEO;
    }

    return MM_ERROR_NONE;
}

s32 aic_player_start_audio(struct aic_player *player)
{
    mm_audio_param_port_format audio_port_format;

    if (player->media_info.has_audio) {
        audio_port_format.port_index = DEMUX_PORT_AUDIO_INDEX;
        audio_port_format.index = 0;

        if (MM_ERROR_NONE != mm_get_parameter(player->demuxer_handle,
                                              MM_INDEX_PARAM_AUDIO_PORT_FORMAT,
                                              &audio_port_format)) {
            loge("mm_get_parameter Error!!!!.\n");
            return MM_ERROR_INSUFFICIENT_RESOURCES;
        }

        if (player->adecoder_handle) {
            loge("please call aic_player_stop,free(adecoder_handle)\n");
            return MM_ERROR_INSUFFICIENT_RESOURCES;
        }

        if (MM_ERROR_NONE != mm_get_handle(&player->adecoder_handle,
                                           MM_COMPONENT_ADEC_NAME, player,
                                           &component_event_callbacks)) {
            loge("unable to get adecoder_handle handle.\n");
            return MM_ERROR_INSUFFICIENT_RESOURCES;
        }

        audio_port_format.port_index = ADEC_PORT_IN_INDEX;

        if (MM_ERROR_NONE != mm_set_parameter(player->adecoder_handle,
                                              MM_INDEX_PARAM_AUDIO_PORT_FORMAT,
                                              &audio_port_format)) {
            mm_param_skip_track skip_track;
            skip_track.port_index = DEMUX_PORT_AUDIO_INDEX;
            mm_set_parameter(player->demuxer_handle,
                             MM_INDEX_VENDOR_DEMUXER_SKIP_TRACK, &skip_track);
            mm_free_handle(player->adecoder_handle);
            player->adecoder_handle = NULL;
            player->media_info.has_audio = 0;
            return MM_ERROR_BAD_PARAMETER;
        }

        if (player->audio_render_handle) {
            loge("please call aic_player_stop,free(audio_render_handle)\n");
            return MM_ERROR_INSUFFICIENT_RESOURCES;
        }

        if (MM_ERROR_NONE != mm_get_handle(&player->audio_render_handle,
                                           MM_COMPONENT_AUDIO_RENDER_NAME,
                                           player,
                                           &component_event_callbacks)) {
            loge("unable to get audio_render_handle handle.\n");
            return MM_ERROR_INSUFFICIENT_RESOURCES;
        }

        if (MM_ERROR_NONE != mm_set_config(player->audio_render_handle,
                                           MM_INDEX_VENDOR_AUDIO_RENDER_INIT,
                                           NULL)) {
            loge("mm_set_config error!!!!.\n");
            return MM_ERROR_INSUFFICIENT_RESOURCES;
        }

        if (player->volume != 0) {
            aic_player_set_volum(player, player->volume);
        }

        if (MM_ERROR_NONE !=
            mm_set_bind(player->demuxer_handle, DEMUX_PORT_AUDIO_INDEX,
                        player->adecoder_handle, ADEC_PORT_IN_INDEX)) {
            loge("mm_set_bind error.\n");
            return MM_ERROR_INSUFFICIENT_RESOURCES;
        }

        if (MM_ERROR_NONE != mm_set_bind(player->adecoder_handle,
                                         ADEC_PORT_OUT_INDEX,
                                         player->audio_render_handle,
                                         AUDIO_RENDER_PORT_IN_AUDIO_INDEX)) {
            loge("mm_set_bind error.\n");
            return MM_ERROR_INSUFFICIENT_RESOURCES;
        }

        player->video_audio_end_mask |= AIC_AUDIO;
    }

    return MM_ERROR_NONE;
}

s32 aic_player_start_clock(struct aic_player *player)
{
#ifdef _CLOCK_COMPONENT_
    if (player->media_info.has_video && player->media_info.has_audio) {
        mm_time_config_clock_state clock_state;

        if (player->clock_handle) {
            loge("please call aic_player_stop,free(clock_handle)\n");
            return MM_ERROR_INSUFFICIENT_RESOURCES;
        }

        if (MM_ERROR_NONE != mm_get_handle(&player->clock_handle,
                                           MM_COMPONENT_CLOCK_NAME, player,
                                           &component_event_callbacks)) {
            loge("unable to get clock_handle handle.\n");
            return MM_ERROR_INSUFFICIENT_RESOURCES;
        }

        if (MM_ERROR_NONE != mm_set_bind(player->clock_handle,
                                         CLOCK_PORT_OUT_VIDEO,
                                         player->video_render_handle,
                                         VIDEO_RENDER_PORT_IN_CLOCK_INDEX)) {
            loge("unable to get video_render handle.\n");
            return MM_ERROR_INSUFFICIENT_RESOURCES;
        }

        if (MM_ERROR_NONE != mm_set_bind(player->clock_handle,
                                         CLOCK_PORT_OUT_AUDIO,
                                         player->audio_render_handle,
                                         AUDIO_RENDER_PORT_IN_CLOCK_INDEX)) {
            loge("unable to get video_render handle.\n");
            return MM_ERROR_INSUFFICIENT_RESOURCES;
        }
        memset(&clock_state, 0x00, sizeof(mm_time_config_clock_state));
        clock_state.state = MM_TIME_CLOCK_STATE_WAITING_FOR_START_TIME;
        clock_state.wait_mask |= MM_CLOCK_PORT0;
        clock_state.wait_mask |= MM_CLOCK_PORT1;
        mm_set_config(player->clock_handle, MM_INDEX_CONFIG_TIME_CLOCK_STATE,
                      &clock_state);
    }
#endif

    return MM_ERROR_NONE;
}

s32 aic_player_start(struct aic_player *player)
{
    s32 ret = MM_ERROR_NONE;

    if (player->state == AIC_PLAYER_STATE_STARTED) {
        loge("player->state has been  in AIC_PLAYER_STATE_STARTED \n");
        return 0;
    }

    if (player->state != AIC_PLAYER_STATE_PREPARED) {
        loge("player->state is not in AIC_PLAYER_STATE_PREPARED ,it can not do this opt\n");
        return -1;
    }

    if (player->sync_flag == AIC_PLAYER_PREPARE_ASYNC) {
        if (player->threadId != 0) {
            printf("[%s:%d]wait pthread_join\n", __FUNCTION__, __LINE__);
            pthread_join(player->threadId, NULL);
            printf("[%s:%d]pthread_join ok\n", __FUNCTION__, __LINE__);
            player->threadId = 0;
        }
    }

    ret = aic_player_start_video(player);
    if ((MM_ERROR_INSUFFICIENT_RESOURCES == ret) || (MM_ERROR_UNSUPPORT == ret)) {
        goto _EXIT;
    }

    ret = aic_player_start_audio(player);
    if (MM_ERROR_INSUFFICIENT_RESOURCES == ret) {
        goto _EXIT;
    }

    ret = aic_player_start_clock(player);
    if (MM_ERROR_INSUFFICIENT_RESOURCES == ret) {
        goto _EXIT;
    }

    if (!player->vdecoder_handle && !player->adecoder_handle) {
        loge("video and audio all do not support!.\n");
        goto _EXIT;
    }
#ifdef _CLOCK_COMPONENT_
    if (player->clock_handle) {
        mm_send_command(player->clock_handle, MM_COMMAND_STATE_SET,
                        MM_STATE_IDLE, NULL);
    }
#endif
    if (player->media_info.has_video && player->video_render_handle &&
        player->vdecoder_handle) {
        mm_send_command(player->video_render_handle, MM_COMMAND_STATE_SET,
                        MM_STATE_IDLE, NULL);
        wait_state(player->video_render_handle, MM_STATE_IDLE);
        mm_send_command(player->vdecoder_handle, MM_COMMAND_STATE_SET,
                        MM_STATE_IDLE, NULL);
        wait_state(player->vdecoder_handle, MM_STATE_IDLE);
    }
    if (player->media_info.has_audio && player->audio_render_handle &&
        player->adecoder_handle) {
        mm_send_command(player->audio_render_handle, MM_COMMAND_STATE_SET,
                        MM_STATE_IDLE, NULL);
        wait_state(player->audio_render_handle, MM_STATE_IDLE);
        mm_send_command(player->adecoder_handle, MM_COMMAND_STATE_SET,
                        MM_STATE_IDLE, NULL);
        wait_state(player->adecoder_handle, MM_STATE_IDLE);
    }
    if (player->demuxer_handle) {
        mm_send_command(player->demuxer_handle, MM_COMMAND_STATE_SET,
                        MM_STATE_IDLE, NULL);
        wait_state(player->demuxer_handle, MM_STATE_IDLE);
    }
    player->state = AIC_PLAYER_STATE_STARTED;

    if (aic_player_play(player)) {
        loge("aic_player_play fail.\n");
        goto _EXIT;
    }

    return 0;

_EXIT:

#ifdef _CLOCK_COMPONENT_
    if (player->clock_handle) {
        mm_free_handle(player->clock_handle);
        player->clock_handle = NULL;
    }
#endif

    if (player->audio_render_handle) {
        mm_free_handle(player->audio_render_handle);
        player->audio_render_handle = NULL;
    }

    if (player->adecoder_handle) {
        mm_free_handle(player->adecoder_handle);
        player->adecoder_handle = NULL;
    }

    if (player->video_render_handle) {
        mm_free_handle(player->video_render_handle);
        player->video_render_handle = NULL;
    }

    if (player->vdecoder_handle) {
        mm_free_handle(player->vdecoder_handle);
        player->vdecoder_handle = NULL;
    }

    return -1;
}

s32 aic_player_switch_track(struct aic_player *player, int track_id)
{
    if (NULL == player) {
        loge("invalid parameter, player is NULL!");
        return -1;
    }

    if (0 == player->media_info.has_audio) {
        loge("current stream not have audio track!");
        return -1;
    }

    if (1 == player->media_info.audio_track_count) {
        loge("current stream only have one audio track!");
        return -1;
    }

    if (track_id < 0 || track_id >= player->media_info.audio_track_count) {
        loge("invalid track id:%d need between [0 %d]\n", track_id, player->media_info.audio_track_count - 1);
        return -1;
    }

    /*mm_send_command cannot transmit a value of 0.*/
    player->current_track_id = track_id + 1;

    printf("<%s:%d> current_track_id:%d\n", __func__, __LINE__, track_id);

    if (player->demuxer_handle) {
        mm_send_command(player->demuxer_handle, MM_COMMAND_STATE_SET, MM_STATE_SWITCH_TRACK, (void *)&(player->current_track_id));
    } else {
        loge("demuxer_handle is NULL!!");
    }

    return 0;
}

s32 aic_player_play(struct aic_player *player)
{

    if (player->state == AIC_PLAYER_STATE_PLAYING) {
        logi("it is already in AIC_PLAYER_STATE_PLAYING\n");
        return 0;
    }
    if (player->state != AIC_PLAYER_STATE_STARTED && player->state != AIC_PLAYER_STATE_PAUSED) {
        loge("player->state:[%d] in AIC_PLAYER_STATE_STARTED or AIC_PLAYER_STATE_PAUSED ,it can not do this opt\n", player->state);
        return -1;
    }

#ifdef _CLOCK_COMPONENT_
        if (player->clock_handle) {
            mm_send_command(player->clock_handle, MM_COMMAND_STATE_SET, MM_STATE_EXECUTING, NULL);
        }
#endif

    if (player->media_info.has_video && player->video_render_handle) {
        mm_send_command(player->video_render_handle, MM_COMMAND_STATE_SET, MM_STATE_EXECUTING, NULL);
        wait_state(player->video_render_handle, MM_STATE_EXECUTING);
    }
    if (player->media_info.has_audio && player->audio_render_handle) {
        mm_send_command(player->audio_render_handle, MM_COMMAND_STATE_SET, MM_STATE_EXECUTING, NULL);
        wait_state(player->audio_render_handle, MM_STATE_EXECUTING);
    }
    if (player->media_info.has_video && player->vdecoder_handle) {
        mm_send_command(player->vdecoder_handle, MM_COMMAND_STATE_SET, MM_STATE_EXECUTING, NULL);
        wait_state(player->vdecoder_handle, MM_STATE_EXECUTING);
    }
    if (player->media_info.has_audio && player->adecoder_handle) {
        mm_send_command(player->adecoder_handle, MM_COMMAND_STATE_SET, MM_STATE_EXECUTING, NULL);
        wait_state(player->adecoder_handle, MM_STATE_EXECUTING);
    }
    if (player->demuxer_handle) {
        mm_send_command(player->demuxer_handle, MM_COMMAND_STATE_SET, MM_STATE_EXECUTING, NULL);
    }

    player->state = AIC_PLAYER_STATE_PLAYING;

    return 0;
}

s32 aic_player_pause(struct aic_player *player)
{
    if (player->state == AIC_PLAYER_STATE_PAUSED) {
        logi("it is already in AIC_PLAYER_STATE_PAUSED\n");
        return aic_player_play(player);
    } else if (player->state != AIC_PLAYER_STATE_PLAYING && player->state != AIC_PLAYER_STATE_PLAYBACK_COMPLETED) {
        loge("player->state:[%d] in AIC_PLAYER_STATE_STARTED or AIC_PLAYER_STATE_PAUSED ,it can not do this opt\n", player->state);
        return -1;
    }
    if (player->media_info.has_audio && player->audio_render_handle && player->adecoder_handle) {
        mm_send_command(player->audio_render_handle, MM_COMMAND_STATE_SET, MM_STATE_PAUSE, NULL);
        wait_state(player->audio_render_handle, MM_STATE_PAUSE);
        mm_send_command(player->adecoder_handle, MM_COMMAND_STATE_SET, MM_STATE_PAUSE, NULL);
        wait_state(player->adecoder_handle, MM_STATE_PAUSE);
    }
    if (player->media_info.has_video && player->video_render_handle && player->vdecoder_handle) {
        mm_send_command(player->video_render_handle, MM_COMMAND_STATE_SET, MM_STATE_PAUSE, NULL);
        wait_state(player->video_render_handle,MM_STATE_PAUSE);
        mm_send_command(player->vdecoder_handle, MM_COMMAND_STATE_SET, MM_STATE_PAUSE, NULL);
        wait_state(player->vdecoder_handle, MM_STATE_PAUSE);
    }
    if (player->demuxer_handle) {
        mm_send_command(player->demuxer_handle, MM_COMMAND_STATE_SET, MM_STATE_PAUSE, NULL);
        wait_state(player->demuxer_handle, MM_STATE_PAUSE);
    }
#ifdef _CLOCK_COMPONENT_
    if (player->clock_handle) {
        mm_send_command(player->clock_handle, MM_COMMAND_STATE_SET, MM_STATE_PAUSE, NULL);
        wait_state(player->clock_handle, MM_STATE_PAUSE);
    }
#endif
        player->state = AIC_PLAYER_STATE_PAUSED;
    return 0;
}

static int do_seek(struct aic_player *player, u64 seek_time)
{
    mm_time_config_timestamp  time_stamp;
    player->seeking = 1;
    time_stamp.timestamp = seek_time;
    if (MM_ERROR_NONE !=  mm_set_config(player->demuxer_handle, MM_INDEX_CONFIG_TIME_POSITION, &time_stamp)) {
        goto _exit;
    }

    player->video_audio_seek_mask = 0;

    if (player->media_info.has_video && player->video_render_handle && player->vdecoder_handle) {
        if(MM_ERROR_NONE !=  mm_set_config(player->video_render_handle, MM_INDEX_CONFIG_TIME_POSITION, &time_stamp)) {
            goto _exit;
        }
        if (MM_ERROR_NONE !=  mm_set_config(player->vdecoder_handle, MM_INDEX_CONFIG_TIME_POSITION, &time_stamp)) {
            goto _exit;
        }
        player->video_audio_seek_mask |= AIC_VIDEO;
        player->video_audio_end_mask |= AIC_VIDEO;

    }

    if (player->media_info.has_audio && player->audio_render_handle && player->adecoder_handle) {
        if(MM_ERROR_NONE !=  mm_set_config(player->audio_render_handle, MM_INDEX_CONFIG_TIME_POSITION, &time_stamp)) {
            goto _exit;
        }
        if (MM_ERROR_NONE !=  mm_set_config(player->adecoder_handle, MM_INDEX_CONFIG_TIME_POSITION, &time_stamp)) {
            goto _exit;
        }
        player->video_audio_seek_mask |= AIC_AUDIO;
        player->video_audio_end_mask |= AIC_AUDIO;
    }

    if (player->media_info.has_video && player->media_info.has_audio && player->clock_handle) {
        if(MM_ERROR_NONE !=  mm_set_config(player->clock_handle, MM_INDEX_CONFIG_TIME_POSITION, &time_stamp)) {
            goto _exit;
        }
    }

    if (MM_ERROR_NONE !=  mm_set_config(player->demuxer_handle, MM_INDEX_VENDOR_CLEAR_BUFFER, &time_stamp)) {
            goto _exit;
    }
    return 0;

_exit:
    loge("seek error!\n");
    player->seeking = 0;
    player->video_audio_seek_mask = 0;
    return -1;

}

s32 aic_player_seek(struct aic_player *player, u64 seek_time)
{
    int ret = 0;
    mm_time_config_timestamp  time_stamp;

    if (!player) {
        loge("player is not created!");
        return -1;
    }

    if (player->seeking) {
        loge("player in seeking\n");
        return -1;
    }
    if ((player->state == AIC_PLAYER_STATE_PREPARED) || (player->state == AIC_PLAYER_STATE_STARTED)) {
        time_stamp.timestamp = seek_time;
        //logd("time_stamp.timestamp:"FMT_d64"\n",time_stamp.timestamp);
        player->seeking = 1;
        if (MM_ERROR_NONE !=  mm_set_config(player->demuxer_handle, MM_INDEX_CONFIG_TIME_POSITION, &time_stamp)) {
            loge("seek error!\n");
            player->seeking = 0;
            ret = -1;
        }
    } else if ((player->state == AIC_PLAYER_STATE_PLAYING) || (player->state == AIC_PLAYER_STATE_PLAYBACK_COMPLETED)) {
        aic_player_pause(player);
        ret = do_seek(player, seek_time);
        if (ret != 0) {
            loge("seek error!\n");
            ret = -1;
        } else {
            aic_player_play(player);
        }
    } else if (player->state == AIC_PLAYER_STATE_PAUSED) {
        ret = do_seek(player, seek_time);
        if (ret != 0) {
            loge("seek error!\n");
            ret = -1;
        } else {
            aic_player_play(player);
        }
    } else {
        return -1;
    }

    return ret;
}

void aic_player_stop_component(struct aic_player *player)
{
    if (player->media_info.has_video) {
        if (player->video_render_handle) {
            mm_send_command(player->video_render_handle, MM_COMMAND_STATE_SET, MM_STATE_IDLE, NULL);
            wait_state(player->video_render_handle, MM_STATE_IDLE);
            mm_send_command(player->video_render_handle, MM_COMMAND_STATE_SET, MM_STATE_LOADED, NULL);
            wait_state(player->video_render_handle, MM_STATE_LOADED);
        }
        if (player->vdecoder_handle) {
            mm_send_command(player->vdecoder_handle, MM_COMMAND_STATE_SET, MM_STATE_IDLE, NULL);
            wait_state(player->vdecoder_handle, MM_STATE_IDLE);
            mm_send_command(player->vdecoder_handle, MM_COMMAND_STATE_SET, MM_STATE_LOADED, NULL);
            wait_state(player->vdecoder_handle, MM_STATE_LOADED);
        }
    }

    if (player->media_info.has_audio) {
        if (player->audio_render_handle) {
            mm_send_command(player->audio_render_handle, MM_COMMAND_STATE_SET, MM_STATE_IDLE, NULL);
            wait_state(player->audio_render_handle,MM_STATE_IDLE);
            mm_send_command(player->audio_render_handle, MM_COMMAND_STATE_SET, MM_STATE_LOADED, NULL);
            wait_state(player->audio_render_handle,MM_STATE_LOADED);
        }
        if (player->adecoder_handle) {
            mm_send_command(player->adecoder_handle, MM_COMMAND_STATE_SET, MM_STATE_IDLE, NULL);
            wait_state(player->adecoder_handle,MM_STATE_IDLE);
            mm_send_command(player->adecoder_handle, MM_COMMAND_STATE_SET, MM_STATE_LOADED, NULL);
            wait_state(player->adecoder_handle,MM_STATE_LOADED);
        }
    }

    if (player->demuxer_handle) {
        mm_send_command(player->demuxer_handle, MM_COMMAND_STATE_SET, MM_STATE_IDLE, NULL);
        wait_state(player->demuxer_handle,MM_STATE_IDLE);
        mm_send_command(player->demuxer_handle, MM_COMMAND_STATE_SET, MM_STATE_LOADED, NULL);
        wait_state(player->demuxer_handle,MM_STATE_LOADED);
    }

#ifdef _CLOCK_COMPONENT_
    if (player->media_info.has_video && player->media_info.has_audio) {
        if (player->clock_handle) {
            mm_send_command(player->clock_handle, MM_COMMAND_STATE_SET, MM_STATE_IDLE, NULL);
            mm_send_command(player->clock_handle, MM_COMMAND_STATE_SET, MM_STATE_LOADED, NULL);
        }
    }
#endif

    if (player->media_info.has_video) {
        if (player->demuxer_handle && player->vdecoder_handle && player->video_render_handle) {
            mm_set_bind(player->demuxer_handle,DEMUX_PORT_VIDEO_INDEX,NULL,0);
            mm_set_bind(NULL,0,player->vdecoder_handle,VDEC_PORT_IN_INDEX);
            mm_set_bind(player->vdecoder_handle,VDEC_PORT_OUT_INDEX,NULL,0);
            mm_set_bind(NULL,0,player->video_render_handle,VIDEO_RENDER_PORT_IN_VIDEO_INDEX);
        }
    }

    if (player->media_info.has_audio) {
        if (player->demuxer_handle && player->adecoder_handle && player->audio_render_handle) {
            mm_set_bind(player->demuxer_handle,DEMUX_PORT_AUDIO_INDEX,NULL,0);
            mm_set_bind(NULL,0,player->adecoder_handle,ADEC_PORT_IN_INDEX);
            mm_set_bind(player->adecoder_handle,ADEC_PORT_OUT_INDEX,NULL,0);
            mm_set_bind(NULL,0,player->audio_render_handle,AUDIO_RENDER_PORT_IN_AUDIO_INDEX);
        }
    }

#ifdef _CLOCK_COMPONENT_
    if (player->media_info.has_video && player->media_info.has_audio) {
        if (player->clock_handle && player->video_render_handle && player->audio_render_handle) {
            mm_set_bind(player->clock_handle,CLOCK_PORT_OUT_VIDEO,NULL,0);
            mm_set_bind(NULL,0,player->audio_render_handle,AUDIO_RENDER_PORT_IN_CLOCK_INDEX);
            mm_set_bind(player->clock_handle,CLOCK_PORT_OUT_AUDIO,NULL,0);
            mm_set_bind(NULL,0,player->video_render_handle,VIDEO_RENDER_PORT_IN_CLOCK_INDEX);
        }
    }
#endif
}


s32 aic_player_stop(struct aic_player *player)
{
    if (player->state == AIC_PLAYER_STATE_STOPPED) {
         loge("player->state has been  in AIC_PLAYER_STATE_STOPPED \n");
         return 0;
    }

    if (player->sync_flag == AIC_PLAYER_PREPARE_ASYNC) {
        if (player->threadId != 0) {
            printf("[%s:%d]pthread_cancel,player->thread_runing:%d\n",__FUNCTION__,__LINE__,player->thread_runing);
            if (player->thread_runing == 1) {
                printf("[%s:%d]pthread_cancel\n",__FUNCTION__,__LINE__);
                pthread_cancel(player->threadId);
            }
            printf("[%s:%d]wait   pthread_join\n",__FUNCTION__,__LINE__);
            pthread_join(player->threadId, NULL);
            printf("[%s:%d]pthread_join ok\n",__FUNCTION__,__LINE__);
            player->threadId = 0;
        }
    }

    aic_player_stop_component(player);

    player->video_audio_end_mask = 0;

    if (player->media_info.has_video) {
        if (player->video_render_handle) {
            mm_param_u32 params;
            params.u32 = (u32)player->video_render_keep_last_frame;
            if (MM_ERROR_NONE != mm_set_parameter(player->video_render_handle,
                                                  MM_INDEX_VENDOR_VIDEO_RENDER_KEEP_LAST_FRAME,
                                                  &params)) {
                logw("set video render keep last frame failed.\n");
            }
            mm_free_handle(player->video_render_handle);
            player->video_render_handle = NULL;
        }
        if (player->vdecoder_handle) {
            mm_free_handle(player->vdecoder_handle);
            player->vdecoder_handle = NULL;
        }
    }

    if (player->media_info.has_audio) {
        if (player->audio_render_handle) {
            mm_free_handle(player->audio_render_handle);
            player->audio_render_handle = NULL;
        }
        if (player->adecoder_handle) {
            mm_free_handle(player->adecoder_handle);
            player->adecoder_handle = NULL;
        }
    }

#ifdef _CLOCK_COMPONENT_
    if (player->media_info.has_video && player->media_info.has_audio) {
        if (player->clock_handle) {
            mm_free_handle(player->clock_handle);
            player->clock_handle = NULL;
        }

    }
#endif

    memset(&player->media_info, 0x00, sizeof(struct aic_parser_av_media_info));
    player->state = AIC_PLAYER_STATE_STOPPED;
    player->seeking = 0;
    return 0;
}

s32 aic_player_destroy(struct aic_player *player)
{
    if (player->state != AIC_PLAYER_STATE_STOPPED) {
        aic_player_stop(player);
    }

    if (player->demuxer_handle) {
        mm_free_handle(player->demuxer_handle);
        player->demuxer_handle = NULL;
    }

    if (player->uri_param) {
        mpp_free(player->uri_param);
        player->uri_param = NULL;
    }

    pthread_mutex_destroy(&player->event_lock);

    mpp_free(player);

    mm_deinit();

    return 0;
}

s32 aic_player_set_event_callback(struct aic_player *player,void* app_data,event_handler event_handle)
{
    player->event_handle = event_handle;
    player->app_data = app_data;
    return 0;
}

s32 aic_player_get_media_info(struct aic_player *player,struct av_media_info *media_info)
{
    if (media_info == NULL) {
        return -1;
    }
    if ((!player->media_info.has_video) && (!player->media_info.has_audio)) {
        return -1;
    }
    media_info->duration = player->media_info.duration;
    media_info->file_size = player->media_info.file_size;
    media_info->has_video = player->media_info.has_video;
    media_info->has_audio = player->media_info.has_audio;
    if (media_info->has_video) {
        media_info->video_stream.width = player->media_info.video_stream.width;
        media_info->video_stream.height = player->media_info.video_stream.height;
    }
    if (media_info->has_audio) {
        if (player->media_info.audio_track_count > MPP_AUDIO_TRACK_MAX_COUNT)
            player->media_info.audio_track_count = MPP_AUDIO_TRACK_MAX_COUNT;
        for (int i = 0; i < player->media_info.audio_track_count; i++) {
            media_info->audio_stream[i].bits_per_sample = player->media_info.audio_stream[i].bits_per_sample;
            media_info->audio_stream[i].nb_channel = player->media_info.audio_stream[i].nb_channel;
            media_info->audio_stream[i].sample_rate = player->media_info.audio_stream[i].sample_rate;
        }
        media_info->audio_track_count = player->media_info.audio_track_count;
    }
    return 0;
}

s32 aic_player_get_screen_size(struct aic_player *player,struct mpp_size *screen_size)
{
    mm_param_screen_size rect = {0};

    if (!player->media_info.has_video || !player->video_render_handle) {
        loge("no video!!!!\n");
        return -1;
    }

    mm_get_parameter(player->video_render_handle, MM_INDEX_VENDOR_VIDEO_RENDER_SCREEN_SIZE, &rect);
    screen_size->width = rect.width;
    screen_size->height = rect.height;
    return 0;
}

s32 aic_player_set_disp_rect(struct aic_player *player,struct mpp_rect *disp_rect)
{
    mm_config_rect rect = {0};

    player->disp_rect = *disp_rect;
    if (!player->media_info.has_video || !player->video_render_handle) {
        return 0;
    }
    rect.left = disp_rect->x;
    rect.top = disp_rect->y;
    rect.width = disp_rect->width;
    rect.height = disp_rect->height;
    mm_set_parameter(player->video_render_handle, MM_INDEX_CONFIG_COMMON_OUTPUT_CROP, &rect);
    return 0;
}


s32 aic_player_get_disp_rect(struct aic_player *player,struct mpp_rect *disp_rect)
{
    mm_config_rect rect;

    if (!player->media_info.has_video || !player->video_render_handle) {
        loge("no video!!!!\n");
        return -1;
    }
    mm_get_parameter(player->video_render_handle, MM_INDEX_CONFIG_COMMON_OUTPUT_CROP, &rect);
    disp_rect->x = rect.left;
    disp_rect->y = rect.top;
    disp_rect->width = rect.width;
    disp_rect->height = rect.height;
    player->disp_rect = *disp_rect;
    return 0;
}


s64 aic_player_get_play_time(struct aic_player *player)
{
    //to do
    if (player->media_info.has_audio) {
        return player->audio_pts;
    } else if (player->media_info.has_video) {
        return player->video_pts;
    } else {
        return -1;
    }
}

s32 aic_player_set_mute(struct aic_player *player)
{
    mm_param_audio_volume volume;
    if (!player->media_info.has_audio || !player->audio_render_handle) {
        return -1;
    }
    if (player->mute) {
        volume.volume = player->volume;
        player->mute = 0;
    } else {
        player->mute = 1;
        volume.volume = 0;
    }
    mm_set_parameter(player->audio_render_handle, MM_INDEX_VENDOR_AUDIO_RENDER_VOLUME, &volume);
    return 0;
}

s32 aic_player_set_volum(struct aic_player *player,s32 vol)
{
    mm_param_audio_volume volume;
    player->volume = vol;
    if (!player->media_info.has_audio || !player->audio_render_handle) {
        return 0;
    }
    volume.volume = vol;
    mm_set_parameter(player->audio_render_handle, MM_INDEX_VENDOR_AUDIO_RENDER_VOLUME, &volume);
    return 0;
}

s32 aic_player_get_volum(struct aic_player *player,s32 *vol)
{
    mm_param_audio_volume volume = {0};
    if (!player->media_info.has_audio || !player->audio_render_handle || !vol) {
        return -1;
    }

    mm_get_parameter(player->audio_render_handle, MM_INDEX_VENDOR_AUDIO_RENDER_VOLUME, &volume);
    *vol = volume.volume;
    player->volume = volume.volume;
    return 0;
}

#define BYTE_ALIGN(x, byte) (((x) + ((byte) - 1))&(~((byte) - 1)))
s32 aic_player_capture(struct aic_player *player, struct aic_capture_info *capture_info)
{
    mm_param_video_capture capture;
    if (!player->media_info.has_video || !player->video_render_handle) {
        loge("no video!!!!\n");
        return -1;
    }
    if (player->state != AIC_PLAYER_STATE_PAUSED) {
        loge("not in AIC_PLAYER_STATE_PAUSED!!!!\n");
        return -1;
    }

    capture.p_file_path = (s8 *)capture_info->file_path;
    capture.width = BYTE_ALIGN(capture_info->width, 16);
    capture.height = BYTE_ALIGN(capture_info->height, 16);
    capture.quality = capture_info->quality;
    if (capture.quality < 1 || capture.quality > 100) {
        capture.quality = 80;
    }
    if (MM_ERROR_NONE != mm_set_config(player->video_render_handle, MM_INDEX_VENDOR_VIDEO_RENDER_CAPTURE, &capture)) {
        loge("no video!!!!\n");
        return -1;
    }
    return 0;
}

s32 aic_player_set_rotation(struct aic_player *player, int rotation_angle)
{
    mm_config_rotation rotation;
    mm_handle handle;
    int use_vdecoder;

    if (rotation_angle != MPP_ROTATION_0 && rotation_angle != MPP_ROTATION_90 &&
        rotation_angle != MPP_ROTATION_180 && rotation_angle != MPP_ROTATION_270) {
        loge("param error!!!!\n");
        return -1;
    }
    player->rotation_angle = rotation_angle;
    if (!player->media_info.has_video) {
        return 0;
    }
    rotation.rotation = rotation_angle;
#ifdef AIC_VE_DRV_V10
    use_vdecoder =
        (player->media_info.video_stream.codec_type == MPP_CODEC_VIDEO_DECODER_MJPEG);
#else
    use_vdecoder = 1;
#endif

    handle = use_vdecoder ? player->vdecoder_handle : player->video_render_handle;
    if (!handle) {
        loge("Not create %s.", use_vdecoder ? "video decoder" : "video render");
        return -1;
    }
    if (MM_ERROR_NONE != mm_set_config(handle, MM_INDEX_CONFIG_COMMON_ROTATE, &rotation)) {
        loge("no video!!!!\n");
        return -1;
    }
    return 0;
}

s32 aic_player_get_rotation(struct aic_player *player)
{
    mm_config_rotation rotation = {0};
    if (!player->media_info.has_video || !player->video_render_handle) {
        loge("no video!!!!\n");
        return -1;
    }

    if (MM_ERROR_NONE != mm_get_config(player->video_render_handle,MM_INDEX_CONFIG_COMMON_ROTATE,&rotation)) {
        loge("no video!!!!\n");
        return -1;
    }
    player->rotation_angle = rotation.rotation;
    return rotation.rotation;
}

static void set_debug_info(struct aic_player *player, int debug_en)
{
    mm_param_u32 params = {0};

    params.u32 = debug_en;
    printf("%s: debug_en=%d, has_video=%d, has_audio=%d\n", __func__, debug_en,
        player->media_info.has_video, player->media_info.has_audio);

    if (player->media_info.has_video) {
        if (player->video_render_handle) {
            mm_set_parameter(player->video_render_handle, MM_INDEX_PARAM_PRINT_DEBUG_INFO, &params);
        }
        if (player->vdecoder_handle) {
            mm_set_parameter(player->vdecoder_handle, MM_INDEX_PARAM_PRINT_DEBUG_INFO, &params);
        }
    }
    if (player->media_info.has_audio) {
        if (player->audio_render_handle) {
            mm_set_parameter(player->audio_render_handle, MM_INDEX_PARAM_PRINT_DEBUG_INFO, &params);
        }
        if (player->adecoder_handle) {
            mm_set_parameter(player->adecoder_handle, MM_INDEX_PARAM_PRINT_DEBUG_INFO, &params);
        }
    }

    if (player->demuxer_handle) {
        mm_set_parameter(player->demuxer_handle, MM_INDEX_PARAM_PRINT_DEBUG_INFO, &params);
    }
}

static void set_decoder_dynamic_rot_flag(struct aic_player *player, int dynamic_rot_flag)
{
#ifndef AIC_VE_DRV_V10
    mm_handle handle = player->vdecoder_handle;
    if (MM_ERROR_NONE != mm_set_config(handle, MM_INDEX_CONFIG_DYNAMIC_ROTATE_FLAG,
            &dynamic_rot_flag)) {
        loge("Not create vdecoder comp.\n");
    }
#endif
}

s32 aic_player_control(struct aic_player *player, enum aic_player_command cmd, void *data)
{
    s32 ret = 0;
    switch (cmd) {
        case AIC_PLAYER_CMD_SET_VIDEO_RENDER_KEEP_LAST_FRAME: {
            if (!data) {
                loge("video render set last frame data is null\n");
                return -1;
            }
            player->video_render_keep_last_frame = *(s8 *)data;
            break;
        }

        case AIC_PLAYER_CMD_SET_DEBUG_INFO:
            set_debug_info(player, *(s32 *)data);
            break;

        case AIC_PLAYER_CMD_SHOW_MEDIA_INFO:
            if (player->demuxer_handle) {
                mm_set_parameter(player->demuxer_handle, MM_INDEX_VENDOR_DEMUXER_SHOW_INFO, NULL);
            }
            break;

        case AIC_PLAYER_CMD_SET_ERR_LOG: {
            if (!data) {
                loge("set err log data is null\n");
                return -1;
            }
            player->err_log_en = *(s32 *)data;
            break;
        }

        case AIC_PLAYER_CMD_SET_DYNAMIC_ROTATE:
            set_decoder_dynamic_rot_flag(player, *(s32 *)data);
            break;

        default:
            return -1;
    }

    return ret;
}
