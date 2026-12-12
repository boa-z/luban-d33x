// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#ifndef AI_VIDEO_DEBUG_SESSION_H
#define AI_VIDEO_DEBUG_SESSION_H
#include "frame_io.h"
#include "video_app.h"
/* Debug-only NV16 replay/capture/review for host and board regression runs.
 * Enabled by AI_DEBUG_* (and the per-application *_REVIEW_FRAME) variables
 * only in -DAI_DEBUG=ON builds; otherwise every call below is a no-op. */
/* Single VIN explicitly enforced when enabled. Owned by capture callback;
 * no global active-session/TLS. Input transaction precedes model admission.
 * Paths/environment must remain unchanged throughout an invocation. */
struct vt_session_config {
 const char *source, *capture, *review, *metadata;
 int loop;
};
/* Borrowed immutable paths must outlive the session. No environment mutation. */
int vt_session_config_env(struct vt_session_config *,const char *,const char *);
int vt_session_preflight_config(int,char **,const struct vt_session_config *);
int vt_session_begin_config(const struct video_capture_info *,void **,const struct vt_session_config *);
struct vt_session {
 struct vt_session_config config;
 struct vt_source source; struct vt_sink capture;
 struct vt_replay replay;
 const char *review, *metadata;
 int width,height,reviewed,failed;
};
const char *vt_review_path(const char *legacy,const char *fallback);
int vt_session_preflight(int argc,char **argv,const char *legacy,const char *fallback);
int vt_session_begin(const struct video_capture_info *,void **,const char *,const char *);
int vt_session_end(void *);
/* 0 success; EOF returns -1/ENODATA, never silently uses camera input. */
int vt_session_input(struct vt_session *,struct video_plane *);
/* Already within caller's paired CPU/DMA transaction. 1 committed,0 disabled,-1 error. */
int vt_session_review(struct vt_session *,const char *,struct video_plane *,int,int,
                      uint32_t,uint32_t,uint64_t,uint64_t,int);
#endif
