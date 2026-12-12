/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <xiaodong.zhao@artinchip.com>
 *  Desc: mpeg4 decore interface
 *
 */

#ifndef _MP4_DECORE_H_
#define _MP4_DECORE_H_

#include <stddef.h>
#include <stdint.h>

struct mpeg4_ctx;

// decore return values
#define DEC_MEMORY             1
#define DEC_BAD_FORMAT         2
#define DEC_INVALID_ARGUMENT   3
#define DEC_NOT_IMPLEMENTED    4

/* Internal: no empty frame, not an error; distinct from DEC_BAD_FORMAT(=2),
 * translated to DEC_NO_EMPTY_FRAME by decore_frame_handler. */
#define DECORE_ACT_NO_EMPTY_FRAME   (-100)

/* Action codes for decore_frame internal control flow. */
#define DECORE_ACT_OK            0
#define DECORE_ACT_RETURN_ZERO   1
#define DECORE_ACT_GOTO_RESTART  3
#define DECORE_ACT_GOTO_NEXT_FRM 4

typedef struct {
    const void *bitstream; // decoder buffer
    uint32_t length;       // length of the decoder stream
} dec_frame_t;

enum PIC_STRUCTURE {
    TOP_FIELD = 1,
    BOTTOM_FIELD,
    FRAME,
};

int decore_init_handler(struct mpeg4_ctx *s);
int decore_release_handler(struct mpeg4_ctx *s);
int decore_frame_handler(struct mpeg4_ctx *s, dec_frame_t *dec_frame);

/*
 * Reap the in flight VE job: wait for its interrupt, then run the render commit
 * that was deferred with it.  Safe when there is no job.  Called before every
 * kick and on every path that can leave a job behind.
 */
void ve_mpeg4_finish_pending(struct mpeg4_ctx *s);

/* Finish a parsed VOP that could not get a frame on the previous call. */
struct _reference;
int decore_resume_picture(struct _reference *ref);

#endif // _DECORE_H_
