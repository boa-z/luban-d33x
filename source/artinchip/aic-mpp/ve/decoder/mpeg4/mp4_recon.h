/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <xiaodong.zhao@artinchip.com>
 *  Desc: mpeg4 recon interface
 *
 */

#ifndef _MP4_RECON_H_
#define _MP4_RECON_H_

#include "mp4_vars.h"

void reconstruct(reference_t *ref);
void reconstruct_bvop(reference_t *ref, int mode);

extern void (*const set_gmc_mv_pointers[4])(struct mp4_state *);

#endif // _MP4_RECON_H_
