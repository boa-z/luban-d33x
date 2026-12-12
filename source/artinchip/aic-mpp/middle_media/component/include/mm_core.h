/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <che.jiang@artinchip.com>
 *  Desc: middle media core desc
 */

#ifndef MM_CORE_h
#define MM_CORE_h

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

#include <mm_component.h>

#define MM_MAX_STRINGNAME_SIZE 1024
#define MM_MIN_STRINGNAME_SIZE 256

#define MM_COMPONENT_DEMUXER_NAME                 "MM.AIC.DEMUXER.ALL"
#define MM_COMPONENT_VDEC_NAME                    "MM.AIC.VDEC.ALL"
#define MM_COMPONENT_VIDEO_RENDER_NAME            "MM.AIC.VIDEORENDER.ALL"
#define MM_COMPONENT_ADEC_NAME                    "MM.AIC.ADEC.ALL"
#define MM_COMPONENT_AUDIO_RENDER_NAME            "MM.AIC.AUDIORENDER.ALL"
#define MM_COMPONENT_CLOCK_NAME                   "MM.AIC.CLOCK.ALL"
#define MM_COMPONENT_MUXER_NAME                   "MM.AIC.MUXER.ALL"
#define MM_COMPONENT_VENC_NAME                    "MM.AIC.VENC.ALL"
#define MM_COMPONENT_AENC_NAME                    "MM.AIC.AENC.ALL"
#define MM_COMPONENT_VIN_NAME                     "MM.AIC.VIN.ALL"
#define MM_COMPONENT_AIN_NAME                     "MM.AIC.AIN.ALL"

#define MM_COMPONENT_DEMUXER_THREAD_PRIORITY      (23)
#define MM_COMPONENT_VDEC_THREAD_PRIORITY         (22)
#define MM_COMPONENT_ADEC_THREAD_PRIORITY         (22)
#define MM_COMPONENT_VIDEO_RENDER_THREAD_PRIORITY (21)
#define MM_COMPONENT_AUDIO_RENDER_THREAD_PRIORITY (22)

#define DEMUX_PORT_AUDIO_INDEX 0
#define DEMUX_PORT_VIDEO_INDEX 1
#define DEMUX_PORT_CLOCK_INDEX 2

#define MUX_PORT_AUDIO_INDEX 0
#define MUX_PORT_VIDEO_INDEX 1
#define MUX_PORT_CLOCK_INDEX 2

#define VDEC_PORT_IN_INDEX  0
#define VDEC_PORT_OUT_INDEX 1

#define VENC_PORT_IN_INDEX  0
#define VENC_PORT_OUT_INDEX 1
#define VENC_MAIN_CHN_NUM   1
#define VENC_SUB_CHN_NUM    0
#define VENC_STRREAM_CHN_NUM  (VENC_MAIN_CHN_NUM + VENC_SUB_CHN_NUM)
#define VENC_MAX_STRREAM_CHNS_NUM     4

#define VIDEO_RENDER_PORT_IN_VIDEO_INDEX 0
#define VIDEO_RENDER_PORT_IN_CLOCK_INDEX 1

#define VIN_PORT_IN_INDEX  0
#define VIN_PORT_OUT_INDEX 1

#define ADEC_PORT_IN_INDEX  0
#define ADEC_PORT_OUT_INDEX 1

#define AENC_PORT_IN_INDEX  0
#define AENC_PORT_OUT_INDEX 1

#define AUDIO_RENDER_PORT_IN_AUDIO_INDEX 0
#define AUDIO_RENDER_PORT_IN_CLOCK_INDEX 1

#define AIN_PORT_IN_INDEX  0
#define AIN_PORT_OUT_INDEX 1
#define AENC_MAX_STREAM_CHNS_NUM     4

#define CLOCK_PORT_OUT_VIDEO 0
#define CLOCK_PORT_OUT_AUDIO 1

typedef enum MM_ERROR_TYPE {
    MM_ERROR_NONE = 0,
    MM_ERROR_UNDEFINED = 1,
    MM_ERROR_UNSUPPORT,
    MM_ERROR_NULL_POINTER,
    MM_ERROR_EMPTY_DATA,
    MM_ERROR_READ_FAILED,
    MM_ERROR_SAME_STATE,
    MM_ERROR_INVALID_STATE,
    MM_ERROR_BAD_PARAMETER,
    MM_ERROR_MB_ERRORS_IN_FRAME,
    MM_ERROR_FORMAT_NOT_DETECTED,
    MM_ERROR_COMPONENT_NOT_FOUND,
    MM_ERROR_PORT_NOT_COMPATIBLE,
    MM_ERROR_INSUFFICIENT_RESOURCES,
    MM_ERROR_INCORRECT_STATE_TRANSITION,

    MM_ERROR_MAX
} MM_ERROR_TYPE;

typedef enum MM_EVENT_TYPE {
    MM_EVENT_CMD_COMPLETE, /**< component has sucessfully completed a command */
    MM_EVENT_ERROR,        /**< component has detected an error condition */
    MM_EVENT_BUFFER_FLAG,  /**< component has detected an EOS */
    MM_EVENT_PORT_FORMAT_DETECTED, /**< Component has detected a supported format. */

    MM_EVENT_VIDEO_RENDER_PTS,
    MM_EVENT_VIDEO_RENDER_FIRST_FRAME,

    MM_EVENT_AUDIO_RENDER_PTS,
    MM_EVENT_AUDIO_RENDER_FIRST_FRAME,

    MM_EVENT_MUXER_NEED_NEXT_FILE,
    MM_EVENT_MAX = 0x7FFFFFFF
} MM_EVENT_TYPE;

static const char * const g_error_str[MM_ERROR_MAX] =
{
    "None", "Undefined", "Unsupport", "NullPointer", "EmptyData",
    "ReadFailed", "SameState", "InvalidState", "BadParameter",
    "MbErrorsInFrame", "FormatNotDetected", "ComponentNotFound",
    "PortNotCompatible", "InsufficientResources", "IncorrectStateTransition"
};

static inline const char *mm_error_to_str(MM_ERROR_TYPE error)
{
    if (error < MM_ERROR_NONE || error >= MM_ERROR_MAX)
        return "Unknown";

    return g_error_str[error];
}

typedef s32 (*mm_component_init)(mm_handle h_component);

typedef struct mm_component_register {
    const char *p_name;
    mm_component_init p_init;
} mm_component_register;

typedef struct mm_bind_info {
    u32 flag;
    u32 port_index; /** port index. */
    mm_handle p_self_comp;
    u32 bind_port_index;   /** bind port index. */
    mm_handle p_bind_comp; /** bind component handle. */
} mm_bind_info;

typedef struct mm_port_param {
    u32 size;           /**< size of the structure in bytes */
    u32 ports;          /**< The number of ports for this component */
    u32 start_port_num; /** first port number for this type of port */
} mm_port_param;

static inline s32 mm_send_command(mm_handle h_component, MM_COMMAND_TYPE cmd,
                                  u32 param, void *p_cmd_data)
{
    mm_component *comp = (mm_component *)h_component;

    if (!comp || !comp->send_command)
        return MM_ERROR_NULL_POINTER;
    return comp->send_command(h_component, cmd, param, p_cmd_data);
}

static inline s32 mm_get_parameter(mm_handle h_component, MM_INDEX_TYPE index,
                                   void *p_param)
{
    mm_component *comp = (mm_component *)h_component;

    if (!comp || !comp->get_parameter)
        return MM_ERROR_NULL_POINTER;
    return comp->get_parameter(h_component, index, p_param);
}

static inline s32 mm_set_parameter(mm_handle h_component, MM_INDEX_TYPE index,
                                   void *p_param)
{
    mm_component *comp = (mm_component *)h_component;

    if (!comp || !comp->set_parameter)
        return MM_ERROR_NULL_POINTER;
    return comp->set_parameter(h_component, index, p_param);
}

static inline s32 mm_get_config(mm_handle h_component, MM_INDEX_TYPE index,
                                void *p_config)
{
    mm_component *comp = (mm_component *)h_component;

    if (!comp || !comp->get_config)
        return MM_ERROR_NULL_POINTER;
    return comp->get_config(h_component, index, p_config);
}

static inline s32 mm_set_config(mm_handle h_component, MM_INDEX_TYPE index,
                                void *p_config)
{
    mm_component *comp = (mm_component *)h_component;

    if (!comp || !comp->set_config)
        return MM_ERROR_NULL_POINTER;
    return comp->set_config(h_component, index, p_config);
}

static inline s32 mm_get_state(mm_handle h_component, MM_STATE_TYPE *p_state)
{
    mm_component *comp = (mm_component *)h_component;

    if (!comp || !comp->get_state || !p_state)
        return MM_ERROR_NULL_POINTER;
    return comp->get_state(h_component, p_state);
}

static inline s32 mm_send_buffer(mm_handle h_component, mm_buffer *p_buffer)
{
    mm_component *comp = (mm_component *)h_component;

    if (!comp || !comp->send_buffer || !p_buffer)
        return MM_ERROR_NULL_POINTER;
    return comp->send_buffer(h_component, p_buffer);
}

static inline s32 mm_giveback_buffer(mm_handle h_component, mm_buffer *p_buffer)
{
    mm_component *comp = (mm_component *)h_component;

    if (!comp || !comp->giveback_buffer || !p_buffer)
        return MM_ERROR_NULL_POINTER;
    return comp->giveback_buffer(h_component, p_buffer);
}

static inline s32 mm_get_buffer(mm_handle h_component, mm_buffer *p_buffer)
{
    mm_component *comp = (mm_component *)h_component;

    if (!comp || !comp->get_buffer || !p_buffer)
        return MM_ERROR_NULL_POINTER;
    return comp->get_buffer(h_component, p_buffer);
}

static inline s32 mm_put_buffer(mm_handle h_component, mm_buffer *p_buffer)
{
    return mm_giveback_buffer(h_component, p_buffer);
}

s32 mm_init();

s32 mm_deinit();

s32 mm_get_handle(mm_handle *p_handle, char *component_name, void *p_app_data,
                  mm_callback *p_cb);

s32 mm_free_handle(mm_handle h_component);

s32 mm_set_bind(mm_handle h_out, u32 out_port, mm_handle h_in, u32 in_port);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif
/* File EOF */
