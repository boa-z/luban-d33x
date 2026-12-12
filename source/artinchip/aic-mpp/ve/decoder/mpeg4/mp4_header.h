/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <xiaodong.zhao@artinchip.com>
 *  Desc: mpeg4 header interface
 *
 */

#ifndef _MP4_HEADER_H_
#define _MP4_HEADER_H_

#include "mp4_vars.h"

int log2_ceil(int arg);

/* All get*hdr functions return 0 if successful, -1 if header is not found, positive error code if an error happens */
int get_vos_hdr(mp4_stream_t *_ld, struct mp4_state *_mp4_state);
int get_vso_hdr(mp4_stream_t *_ld, struct mp4_state *_mp4_state);
int get_vol_hdr(mp4_stream_t *_ld, struct mp4_state *_mp4_state);
int get_shv_hdr(mp4_stream_t *_ld, struct mp4_state *_mp4_state);
int get_gop_hdr(mp4_stream_t *_ld, struct mp4_state *_mp4_state);
int get_vop_hdr(mp4_stream_t *_ld, struct mp4_state *_mp4_state);
int get_packet_hdr(mp4_stream_t *_ld, struct mp4_state *_mp4_state);
void get_usr_hdr(mp4_stream_t *_ld, struct mp4_state *_mp4_state);

int get_use_intra_dc_vlc(int quantizer, int intra_dc_vlc_thr);

int next_bits(mp4_stream_t *_ld, int nbits);
int byte_align(mp4_stream_t *_ld);
int byte_aligned(mp4_stream_t *_ld, int nbits);
void next_start_code(mp4_stream_t *_ld, struct mp4_state *_mp4_state);
void next_resync_marker(mp4_stream_t *ld, struct mp4_state *mp4_state);
int next_bits_byte_aligned(mp4_stream_t *_ld, int nbit, int short_video_header);

int next_bits_resync_marker(mp4_stream_t *ld, struct mp4_state *mp4_state);
int get_resync_marker(mp4_stream_t *_ld, struct mp4_state *_mp4_state);
int check_sync_marker(mp4_stream_t *ld);

#endif // _MP4_HEADER_H_
