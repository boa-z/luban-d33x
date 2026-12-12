/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <xiaodong.zhao@artinchip.com>
 *  Desc: mpeg4 vldr interface
 *
 */

#ifndef _VLDR_H_
#define _VLDR_H_

#include "mp4_vars.h"

#define ERR (65535) // 0xFFFF
#define ESC (7167)

event_t rvld_inter_dct(mp4_stream_t * _ld);
event_t rvld_intra_dct(mp4_stream_t * _ld);

#endif // _VLDR_H_
