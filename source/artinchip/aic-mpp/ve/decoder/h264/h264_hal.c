/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <qi.xu@artinchip.com>
 *  Desc: h264 register config
 *
 */
#include <stdlib.h>
#include <string.h>

#include "ve_top_register.h"
#include "h264_decoder.h"
#include "ve.h"
#include "mpp_log.h"

#define MAX(a,b) ((a) > (b) ? (a) : (b))

/*
 * V1: VE_STATUS_REG (0x128) contains both irq flags and detail error bits
 * V2: GLB_STATUS_REG (0x1008) has irq flags, AVC_STATUS_REG (0x11A0) has detail
 * Both V1 and V2 share the same bit layout [31:28] for error_case.
 */
#ifdef AIC_VE_DRV_V10
#define VE_DETAIL_STATUS_REG  VE_STATUS_REG
#else
#define VE_DETAIL_STATUS_REG  AVC_STATUS_REG
#endif

static void write_reg(unsigned long reg_addr, u32 val, FILE* fp)
{
	write_reg_u32(reg_addr, val);

	if(fp) {
		fprintf(fp, "write_reg %08x %08x\n", (u32)reg_addr, val);
	}
}

static u32 read_reg(unsigned long reg_addr)
{
	return read_reg_u32(reg_addr);
}

#if H264_SLICE_TRACE
static void dump_regs(struct h264_dec_ctx *s)
{
	printf("===== VPU ====\n");
	int i=0;
	for (i=0; i<0xff; i+=4) {
		printf("reg: %08x, val: %08x\n", i, read_reg(s->regs_base+i));
	}

	printf("===== AVC TOP ====\n");
	for (i=0; i<0x1ff; i+=4) {
		printf("reg: %08x, val: %08x\n", AVC_TOP_BASE_ADDR +i, read_reg(s->regs_base+AVC_TOP_BASE_ADDR+i));
	}

	printf("===== AVC VLD ====\n");
	for (i=0; i<0x1ff; i+=4) {
		printf("reg: %08x, val: %08x\n", AVC_VLD_BASE_ADDR+i, read_reg(s->regs_base+AVC_VLD_BASE_ADDR+i));
	}

	printf("===== AVC MB ====\n");
	for (i=0; i<0x1ff; i+=4) {
		printf("reg: %08x, val: %08x\n", AVC_MB_BASE_ADDR+i, read_reg(s->regs_base+AVC_MB_BASE_ADDR+i));
	}

	printf("===== AVC TQ ====\n");
	for (i=0; i<0x1ff; i+=4) {
		printf("reg: %08x, val: %08x\n", AVC_TQ_BASE_ADDR+i, read_reg(s->regs_base+AVC_TQ_BASE_ADDR+i));
	}

	printf("===== AVC MC ====\n");
	for (i=0; i<0x1ff; i+=4) {
		printf("reg: %08x, val: %08x\n", AVC_MC_BASE_ADDR+i, read_reg(s->regs_base+AVC_MC_BASE_ADDR+i));
	}

	printf("===== AVC DBLK ====\n");
	for (i=0; i<0x1ff; i+=4) {
		printf("reg: %08x, val: %08x\n", AVC_DBLK_BASE_ADDR+i, read_reg(s->regs_base+AVC_DBLK_BASE_ADDR+i));
	}
}

static const char *slice_trace_type(int type)
{
	static const char *name[] = {"P", "B", "I", "SP", "SI"};

	return (type >= 0 && type < 5) ? name[type] : "?";
}

/*
 * Remember the frame slot and the reference indices of the first pictures of
 * the stream. Only the first SLICE_TRACE_NUM pictures are stored, so a VE
 * timeout can be diagnosed without running a debug log for hours.
 */
static void slice_trace_record(struct h264_dec_ctx *s)
{
	struct timeval tv;
	struct h264_slice_trace *t;
	struct h264_picture *cur_pic = s->frame_info.cur_pic_ptr;
	struct h264_sps_info *cur_sps = s->sps_buffers[s->active_sps_id];
	int num_ref, i, n;

	if (s->slice_trace_cnt >= SLICE_TRACE_NUM)
		return;
	/* one record per picture, the second slice of a picture is the same */
	if (s->sh.first_mb_in_slice != 0)
		return;
	if (!cur_pic)
		return;
	/* a retry of the same picture carries the same state, skip it */
	if (s->slice_trace_cnt > 0) {
		struct h264_slice_trace *last =
			&s->slice_trace[s->slice_trace_cnt - 1];

		if (last->poc == cur_pic->field_poc[0] &&
		    last->frame_num == s->sh.frame_num &&
		    last->cur_buf_idx == (int)cur_pic->buf_idx)
			return;
	}

	t = &s->slice_trace[s->slice_trace_cnt];
	memset(t, 0, sizeof(*t));
	t->seq = ++s->slice_trace_seq;
	t->idr = s->idr_pic_flag;
	t->poc = cur_pic->field_poc[0];
	t->frame_num = s->sh.frame_num;
	t->slice_type = s->sh.slice_type;
	t->first_mb_in_slice = s->sh.first_mb_in_slice;
	t->nal_ref_idc = s->nal_ref_idc;
	t->cur_slice_num = s->cur_slice_num;
	t->cur_buf_idx = (int)cur_pic->buf_idx;
	t->cur_y_addr = cur_pic->frame ? cur_pic->frame->phy_addr[0] : 0;

	for (i = 0; i < SLICE_TRACE_REF_MAX; i++)
		t->ref_buf_idx[i] = -1;

	/* the ref list is only built for P/B slices; list0[i] is exactly what
	 * goes into the VE reference register, -1 means parent == NULL */
	if (s->sh.slice_type != H264_SLICE_I &&
	    s->sh.slice_type != H264_SLICE_SI) {
		num_ref = s->sh.num_ref_idx[0];
		t->num_ref = num_ref;
		n = num_ref < SLICE_TRACE_REF_MAX ? num_ref : SLICE_TRACE_REF_MAX;
		for (i = 0; i < n; i++) {
			struct h264_picture *ref =
				s->frame_info.ref_list[0][i].parent;

			t->ref_refrence[i] = s->frame_info.ref_list[0][i].refrence;
			if (ref) {
				t->ref_valid[i] = 1;
				t->ref_buf_idx[i] = (int)ref->buf_idx;
				t->ref_y_addr[i] = ref->frame ?
					ref->frame->phy_addr[0] : 0;
			}
		}
	}

	t->short_ref_cnt = s->short_ref_count;
	t->long_ref_cnt = s->long_ref_count;
	n = t->short_ref_cnt < SLICE_TRACE_REF_MAX ?
		t->short_ref_cnt : SLICE_TRACE_REF_MAX;
	for (i = 0; i < n; i++) {
		struct h264_picture *ref = s->frame_info.short_ref[i];

		t->short_ref_buf[i] = ref ? (int)ref->buf_idx : -1;
		t->short_ref_refrence[i] = ref ? ref->refrence : -1;
	}

	t->max_num_ref_frames = cur_sps ? cur_sps->max_num_ref_frames : -1;
	t->max_valid_frame_num = s->frame_info.max_valid_frame_num;
	t->empty_num = fm_get_free_frame_num(s->decoder.fm);
	t->render_num = fm_get_render_frame_num(s->decoder.fm);

	t->decode_mb_num = s->decode_mb_num;
	t->mbs_in_pic = s->mbs_in_pic;
	t->avcc = s->avcc;
	t->detect = s->detect;
	t->multi_slice = s->multi_slice;
	if (s->curr_packet) {
		t->pkt_size = (int)s->curr_packet->size;
		t->pkt_phy_offset = (int)s->curr_packet->phy_offset;
	}
	t->slice_offset = s->slice_offset;
	t->bit_offset = s->bit_offset;
	t->cur_slice_bit_len = s->cur_slice_bit_len;
	t->error = s->error;

	t->pic_idx = (int)s->pic_count;
	t->nal_unit_type = s->nal_unit_type;
	t->sps_id = s->active_sps_id;
	t->pps_id = s->active_pps_id;
	t->qp_y = s->sh.qp_y;
	t->deblocking_filter = s->sh.deblocking_filter;
	if (s->pps_buffers[s->active_pps_id]) {
		t->entropy_cabac =
			s->pps_buffers[s->active_pps_id]->entropy_coding_flag;
		t->weighted_pred =
			s->pps_buffers[s->active_pps_id]->weighted_pred_flag;
	} else {
		t->entropy_cabac = -1;
		t->weighted_pred = -1;
	}

	gettimeofday(&tv, NULL);
	t->ts_us = (unsigned long long)tv.tv_sec * 1000000 + tv.tv_usec;

	if (s->curr_packet && s->curr_packet->data) {
		int avail = (int)s->curr_packet->size - s->slice_offset;
		int copy = avail < (int)sizeof(t->nal_bytes) ?
			avail : (int)sizeof(t->nal_bytes);

		t->nal_len = avail > 0 ? avail : 0;
		if (copy > 0)
			memcpy(t->nal_bytes,
			       s->curr_packet->data + s->slice_offset, copy);
	}

	s->slice_trace_cnt++;
}

static void slice_trace_dump(struct h264_dec_ctx *s)
{
	int i, k;

	printf("====> slice trace: dec %p, %d picture(s) from stream start\n",
		s, s->slice_trace_cnt);
	for (i = 0; i < s->slice_trace_cnt; i++) {
		struct h264_slice_trace *t = &s->slice_trace[i];

		printf(" [%d] seq %u %s%s poc %d fnum %d mb %d nalref %d | "
			"cur slot %d y %08x\n",
			i, t->seq, slice_trace_type(t->slice_type),
			t->idr ? "/IDR" : "", t->poc, t->frame_num,
			t->first_mb_in_slice, t->nal_ref_idc,
			t->cur_buf_idx, t->cur_y_addr);
		printf("     list0 (nref %d):", t->num_ref);
		for (k = 0; k < SLICE_TRACE_REF_MAX; k++) {
			if (k >= t->num_ref)
				break;
			if (!t->ref_valid[k]) {
				printf(" [%d]NULL", k);
				continue;
			}
			printf(" [%d]slot %d y %08x refrence %d", k,
			       t->ref_buf_idx[k], t->ref_y_addr[k],
			       t->ref_refrence[k]);
		}
		printf("\n");
		printf("     shref %d (", t->short_ref_cnt);
		for (k = 0; k < SLICE_TRACE_REF_MAX; k++) {
			if (k >= t->short_ref_cnt)
				break;
			printf("%s[%d]slot %d refrence %d", k ? " " : "",
			       k, t->short_ref_buf[k], t->short_ref_refrence[k]);
		}
		printf(") lref %d maxref %d frames %d free %d rend %d\n",
		       t->long_ref_cnt, t->max_num_ref_frames,
		       t->max_valid_frame_num, t->empty_num, t->render_num);
		printf("     avcc %d detect %d mslice %d pkt size %d off %d | "
			"slice_off %d bit_off %d slice_bits %d | mb_dec %d/%d err %d\n",
		       t->avcc, t->detect, t->multi_slice, t->pkt_size,
		       t->pkt_phy_offset, t->slice_offset, t->bit_offset,
		       t->cur_slice_bit_len, t->decode_mb_num, t->mbs_in_pic,
		       t->error);
		printf("     sps %d pps %d qp %d deblk %d cabac %d wpred %d "
			"nal %d | pic_idx %d ts %llu\n",
		       t->sps_id, t->pps_id, t->qp_y, t->deblocking_filter,
		       t->entropy_cabac, t->weighted_pred, t->nal_unit_type,
		       t->pic_idx, t->ts_us);
		printf("     nal_len %d bytes:", t->nal_len);
		for (k = 0; k < (int)sizeof(t->nal_bytes); k++) {
			if (k >= t->nal_len)
				break;
			printf(" %02x", t->nal_bytes[k]);
		}
		printf("\n");
	}
}
#endif /* H264_SLICE_TRACE */

/* Locate a picture inside picture[] (slot 0..31), -1 if it is not part of it. */
static int h264_pic_slot(struct h264_picture *pics, struct h264_picture *pic)
{
	int i;

	for (i = 0; i < 32; i++) {
		if (pic == &pics[i])
			return i;
	}

	return -1;
}

/* Dump every bound picture and check its slot/frame id match. */
static int h264_check_picture_slots(struct h264_dec_ctx *s)
{
	struct h264_picture *pics = s->frame_info.picture;
	int i, bad = 0;

	for (i = 0; i < s->frame_info.max_valid_frame_num && i < 32; i++) {
		struct h264_picture *pic = &pics[i];

		if (!pic->frame)
			continue;
		if (pic->buf_idx != (u32)i ||
		    pic->frame->mpp_frame.id != i) {
			printf("  !! picture[%d]: buf_idx %u, frame id %d\n",
				i, pic->buf_idx, pic->frame->mpp_frame.id);
			bad++;
		}
		printf("  pic[%2d] y %08x cb %08x cr %08x poc %d/%d fn %d refrence %d\n",
			i, pic->frame->phy_addr[0], pic->frame->phy_addr[1],
			pic->frame->phy_addr[2], pic->field_poc[0],
			pic->field_poc[1], pic->frame_num, pic->refrence);
	}

	return bad;
}

/* Check that cur_pic_ptr still points into picture[] and matches its slot. */
static int h264_check_cur_pic(struct h264_dec_ctx *s)
{
	struct h264_picture *pics = s->frame_info.picture;
	struct h264_picture *cur = s->frame_info.cur_pic_ptr;
	int slot;

	if (!cur)
		return 0;

	slot = h264_pic_slot(pics, cur);
	if (slot < 0) {
		printf("  !! cur_pic_ptr %p outside picture[]\n", cur);
		return 1;
	}

	printf("  cur slot %d, buf_idx %u, frame_id %d, frame %p\n",
		slot, cur->buf_idx, cur->frame ? cur->frame->mpp_frame.id : -1,
		cur->frame);
	if (cur->frame && cur->buf_idx != (u32)slot)
		return 1;

	return 0;
}

/* Check the short term reference list. */
static int h264_check_short_refs(struct h264_dec_ctx *s)
{
	struct h264_picture *pics = s->frame_info.picture;
	int i, slot, bad = 0;

	for (i = 0; i < s->short_ref_count && i < 32; i++) {
		struct h264_picture *ref = s->frame_info.short_ref[i];

		if (!ref) {
			printf("  !! short_ref[%d] NULL\n", i);
			bad++;
			continue;
		}

		slot = h264_pic_slot(pics, ref);
		if (slot < 0) {
			printf("  !! short_ref[%d] %p outside picture[]\n",
				i, ref);
			bad++;
			continue;
		}
		printf("  short_ref[%d] slot %d refrence %d fn %d frame_id %d\n",
			i, slot, ref->refrence, ref->frame_num,
			ref->frame ? ref->frame->mpp_frame.id : -1);
	}

	return bad;
}

/* Dump the long term reference list (it may legitimately be sparse). */
static int h264_check_long_refs(struct h264_dec_ctx *s)
{
	struct h264_picture *pics = s->frame_info.picture;
	int i, slot;

	for (i = 0; i < 32; i++) {
		struct h264_picture *ref = s->frame_info.long_ref[i];

		if (!ref)
			continue;
		slot = h264_pic_slot(pics, ref);
		printf("  long_ref[%d] slot %d refrence %d\n", i, slot,
		       slot >= 0 ? ref->refrence : -1);
	}

	return 0;
}

/* Dump the internal buffers handed to the VE. */
static void h264_dump_ve_buffers(struct h264_dec_ctx *s)
{
	printf("  bufs: col %08x dblk_y %08x dblk_c %08x intrap %08x "
		"mb_info %08x mb_col %08x\n",
	       s->frame_info.col_buf ? s->frame_info.col_buf->phy_addr : 0,
	       s->frame_info.dblk_y_buf ? s->frame_info.dblk_y_buf->phy_addr : 0,
	       s->frame_info.dblk_c_buf ? s->frame_info.dblk_c_buf->phy_addr : 0,
	       s->frame_info.intrap_buf ? s->frame_info.intrap_buf->phy_addr : 0,
	       s->frame_info.mb_info_buf ? s->frame_info.mb_info_buf->phy_addr : 0,
	       s->frame_info.mb_col_info_buf ?
		       s->frame_info.mb_col_info_buf->phy_addr : 0);
}

/*
 * Check the decoder side state that the VE relies on. Any violation here means
 * the picture/ref bookkeeping was corrupted (or a frame was reused while it is
 * still a reference). Only called when the VE times out.
 */
static void h264_check_state(struct h264_dec_ctx *s)
{
	int bad = 0;

	printf("====> h264 state: dec %p, pics %u pkts %u, cur_pic %p\n",
		s, s->pic_count, s->pkt_count, s->frame_info.cur_pic_ptr);

	bad += h264_check_picture_slots(s);
	bad += h264_check_cur_pic(s);
	bad += h264_check_short_refs(s);
	bad += h264_check_long_refs(s);

	h264_dump_ve_buffers(s);

	printf("  %s\n", bad ? "STATE CHECK FAILED" : "state check ok");
}

static void ve_config_ve_top_reg(struct h264_dec_ctx *s)
{
	write_reg(s->regs_base + VE_CLK_REG, 1, s->fp_reg);
	write_reg(s->regs_base + VE_RST_REG, RST_AVC_PIC_MODULE, s->fp_reg);

	while(1) {
		u32 tmp = 0;
		tmp = read_reg(s->regs_base + VE_RST_REG);
		if ((tmp>>16) == 0)
			break;
	}

#ifndef AIC_VE_DRV_V10
	write_reg(s->regs_base + GLB_CODEC_TYPE_REG, 0, s->fp_reg);
#endif
	write_reg(s->regs_base + VE_INIT_REG, 1, s->fp_reg);
	write_reg(s->regs_base + VE_IRQ_REG, 1, s->fp_reg);
	write_reg(s->regs_base + VE_AVC_EN_REG, 1, s->fp_reg);
}

static void ve_reset_pic_info_reg(struct h264_dec_ctx *s)
{
	write_reg(s->regs_base + VE_RST_REG, RST_PIC_MODULE, s->fp_reg);
	while (1) {
		u32 tmp = 0;
		tmp = read_reg(s->regs_base + VE_RST_REG);
		if ((tmp>>16) == 0)
			break;
	}
#ifndef AIC_VE_DRV_V10
	write_reg(s->regs_base + GLB_CODEC_TYPE_REG, 0, s->fp_reg);
#endif
	write_reg(s->regs_base + VE_IRQ_REG, 1, s->fp_reg);
	write_reg(s->regs_base + VE_AVC_EN_REG, 1, s->fp_reg);
}

// enable irq here, because it will disable irq in irq_handle function
static void enable_irq(struct h264_dec_ctx *s)
{
	write_reg(s->regs_base + VE_IRQ_REG, 1, s->fp_reg);
}

static void config_sps(struct h264_dec_ctx *s)
{
#ifndef AIC_VE_DRV_V10
	// set pic init
	u32 first_mb = s->sh.first_mb_in_slice == 0;
	write_reg(s->regs_base + GLB_CTRL_REG, first_mb, s->fp_reg);
#endif
	if(s->fp_reg)
		fprintf(s->fp_reg, "// config sequence parameter set\n");

	struct h264_sps_info* cur_sps = s->sps_buffers[s->active_sps_id];
	struct reg_avc_sps avc_sps = {0};
	u32* pVal;

	pVal = (u32*)&avc_sps;

	avc_sps.direct_8x8_inference_flag = cur_sps->direct_8x8_inference_flag;
	avc_sps.mb_adaptive_frame_filed_flag = cur_sps->mbaff;
	avc_sps.frame_mbs_only_flag = cur_sps->frame_mbs_only_flag;
	avc_sps.pic_height_in_map_units_minus1 = cur_sps->pic_mb_height - 1;
	avc_sps.pic_width_in_mbs_minus1 = cur_sps->pic_mb_width - 1;
	avc_sps.chroma_format_idc = cur_sps->chroma_format_idc;
	avc_sps.uv_interleave = (s->pix_format == MPP_FMT_NV12 ||
		s->pix_format == MPP_FMT_NV21);
	avc_sps.uv_alter = s->pix_format == MPP_FMT_NV21;
#ifdef AIC_VE_DRV_V10
	avc_sps.pic_init = (s->sh.first_mb_in_slice == 0);
#endif
	write_reg(s->regs_base + AVC_SPS_REG, *pVal, s->fp_reg);

#ifndef AIC_VE_DRV_V10
	if (s->fp_reg)
		fprintf(s->fp_reg, "// config picture size\n");
	struct reg_glb_pic_size pic_size = { 0 };

	pic_size.pic_x_size = (cur_sps->pic_mb_width) * 16;
	pic_size.pic_y_size = (2 - cur_sps->frame_mbs_only_flag) *
		(cur_sps->pic_mb_height) * 16;

	pVal = (u32*)&pic_size;
	write_reg(s->regs_base + GLB_PIC_SIZE_REG, *pVal, s->fp_reg);

	struct reg_glb_mb_size mb_size = { 0 };
	mb_size.pic_mb_x = cur_sps->pic_mb_width - 1;
	mb_size.pic_mb_y = cur_sps->pic_mb_height - 1;
	pVal = (u32*)&mb_size;
	write_reg(s->regs_base + GLB_PIC_MB_SIZE_REG, *pVal, s->fp_reg);
#endif
}

static void config_avc_pps_register(struct h264_dec_ctx *s)
{
	struct h264_pps_info* cur_pps = s->pps_buffers[s->active_pps_id];
	struct reg_avc_pps avc_pps = {0};
	u32* pVal;

	if(s->fp_reg)
		fprintf(s->fp_reg, "// config picture parameter set\n");

	pVal = (u32*)(&avc_pps);

	avc_pps.constrained_intra_pred_flag = cur_pps->constrained_intra_pred_flag;
	avc_pps.entropy_coding_mode_flag = cur_pps->entropy_coding_flag;
	avc_pps.num_ref_idx_l0_active_minus1_pic = cur_pps->num_ref_idx[0] - 1;
	avc_pps.num_ref_idx_l1_active_minus1_pic = cur_pps->num_ref_idx[1] - 1;
	avc_pps.transform_8x8_mode_flag = cur_pps->transform_8x8_mode_flag;
	avc_pps.weighted_bipred_idc = cur_pps->weighted_bipred_flag;
	avc_pps.weighted_pred_flag = cur_pps->weighted_pred_flag;

	write_reg(s->regs_base + AVC_PPS_REG, *pVal, s->fp_reg);
}

#ifdef AIC_VE_DRV_V10
static void config_avc_sh_register_v10(struct h264_dec_ctx *s,
	struct h264_slice_header* sh,
	struct h264_pps_info* cur_pps,
	struct h264_sps_info* cur_sps,
	int mb_x, int mb_y)
{
	u32* pVal;
	struct reg_avc_sh1 avc_sh1 = {0};
	struct reg_avc_sh2 avc_sh2 = {0};
	struct reg_avc_shs_wp avc_wp = {0};
	struct reg_avc_shs_qp avc_qp = {0};

	pVal = (u32*)(&avc_sh1);
	avc_sh1.slice_type = sh->slice_type;
	avc_sh1.cabac_init_idc = sh->cabac_init_idc;
	avc_sh1.nal_ref_flag = (s->nal_ref_idc != 0);
	avc_sh1.direct_spatial_mv_pred_flag = sh->direct_spatial_mv_pred;
	avc_sh1.bottom_field_flag = sh->bottom_field_flag;
	avc_sh1.field_pic_flag = sh->field_pic_flag;
	avc_sh1.first_slice_in_pic = (sh->first_mb_in_slice == 0);
	avc_sh1.first_mb_x = mb_x;
	avc_sh1.first_mb_y = mb_y;
	write_reg(s->regs_base + AVC_SHS1_REG, *pVal, s->fp_reg);

	pVal = (u32*)(&avc_sh2);
	avc_sh2.slice_beta_offset_div2 = sh->slice_beta_offset_div2;
	avc_sh2.slice_alpha_offset_div2 = sh->slice_alpha_c0_offset_div2;
	avc_sh2.disable_deblocking_filter_idc = sh->deblocking_filter;
	avc_sh2.num_ref_idx_active_override_flag = sh->num_ref_idx_active_override;
	avc_sh2.num_ref_idx_l0_active_minus1 = sh->num_ref_idx[0] - 1;
	avc_sh2.num_ref_idx_l1_active_minus1 = sh->num_ref_idx[1] - 1;
	write_reg(s->regs_base + AVC_SHS2_REG, *pVal, s->fp_reg);

	pVal = (u32*)(&avc_wp);
	avc_wp.chroma_log2_weight_denom = sh->pwt.chroma_log2_weight_denom;
	avc_wp.luma_log2_weight_denom = sh->pwt.luma_log2_weight_denom;
	write_reg(s->regs_base + AVC_SHS_WP_REG, *pVal, s->fp_reg);

	pVal = (u32*)(&avc_qp);
	avc_qp.chroma_qp_idx_offset = cur_pps->chroma_qp_index_offset[0];
	avc_qp.second_chroma_qp_idx_offset = cur_pps->chroma_qp_index_offset[1];
	avc_qp.slice_qpy = sh->qp_y;
	write_reg(s->regs_base + AVC_SHS_QP_REG, *pVal, s->fp_reg);
}
#else
static void config_avc_sh_register_legacy(struct h264_dec_ctx *s,
	struct h264_slice_header* sh,
	struct h264_pps_info* cur_pps,
	struct h264_sps_info* cur_sps,
	int mb_x, int mb_y)
{
	u32* pVal;
	struct reg_avc_slice_type slice_type = { 0 };
	slice_type.bottom_field_flag = sh->bottom_field_flag;
	slice_type.field_pic_flag = sh->field_pic_flag;
	slice_type.slice_type = sh->slice_type;
	slice_type.nal_ref_flag = (s->nal_ref_idc != 0);
	pVal = (u32*)(&slice_type);
	write_reg(s->regs_base + AVC_SLICE_TYPE_REG, *pVal, s->fp_reg);

	struct reg_fst_mb_addr fst_mb_addr = { 0 };
	fst_mb_addr.first_mb_x = mb_x;
	fst_mb_addr.first_mb_y = mb_y;
	fst_mb_addr.first_slice_in_pic = (sh->first_mb_in_slice == 0);
	pVal = (u32*)(&fst_mb_addr);
	write_reg(s->regs_base + AVC_FST_MB_ADDR_REG, *pVal, s->fp_reg);

	write_reg(s->regs_base + AVC_MV_PRED_FLAG_REG, sh->direct_spatial_mv_pred,
		s->fp_reg);

	struct reg_avc_ref_idx_num ref_idx_val = {0};
	ref_idx_val.num_ref_idx_active_override_flag =
		sh->num_ref_idx_active_override;
	ref_idx_val.num_ref_idx_l0_active_minus1 = sh->num_ref_idx[0] - 1;
	ref_idx_val.num_ref_idx_l1_active_minus1 = sh->num_ref_idx[1] - 1;
	pVal = (u32*)(&ref_idx_val);
	write_reg(s->regs_base + AVC_REF_IDX_NUM_REG, *pVal, s->fp_reg);

	struct reg_avc_dblk_config dblk_cfg = { 0 };
	dblk_cfg.disable_deblocking_filter_idc = sh->deblocking_filter;
	dblk_cfg.slice_alpha_offset_div2 = sh->slice_alpha_c0_offset_div2;
	dblk_cfg.slice_beta_offset_div2 = sh->slice_beta_offset_div2;
	pVal = (u32*)(&dblk_cfg);
	write_reg(s->regs_base + AVC_DBLK_CFG_REG, *pVal, s->fp_reg);

	struct reg_avc_wp_cfg wp_cfg = { 0 };
	wp_cfg.chroma_log2_weight_denom = sh->pwt.chroma_log2_weight_denom;
	wp_cfg.luma_log2_weight_denom = sh->pwt.luma_log2_weight_denom;
	pVal = (u32*)(&wp_cfg);
	write_reg(s->regs_base + AVC_WP_CFG_REG, *pVal, s->fp_reg);

	struct reg_avc_slice_qp slice_qp = { 0 };
	slice_qp.chroma_qp_idx_offset = cur_pps->chroma_qp_index_offset[0];
	slice_qp.second_chroma_qp_idx_offset = cur_pps->chroma_qp_index_offset[1];
	slice_qp.slice_qpy = sh->qp_y;
	pVal = (u32*)(&slice_qp);
	write_reg(s->regs_base + AVC_SHS_QP_REG, *pVal, s->fp_reg);

	write_reg(s->regs_base + AVC_CABAC_CFG_REG, sh->cabac_init_idc, s->fp_reg);
}
#endif

static void config_avc_sh_register(struct h264_dec_ctx *s)
{
	struct h264_slice_header* sh = &s->sh;
	struct h264_pps_info* cur_pps = s->pps_buffers[s->active_pps_id];
	struct h264_sps_info* cur_sps = s->sps_buffers[s->active_sps_id];
	int mb_y = (sh->first_mb_in_slice / cur_sps->pic_mb_width) << cur_sps->mbaff;
	int mb_x = sh->first_mb_in_slice % cur_sps->pic_mb_width;

	if(s->fp_reg)
		fprintf(s->fp_reg, "// config slice header\n");

#ifdef AIC_VE_DRV_V10
	config_avc_sh_register_v10(s, sh, cur_pps, cur_sps, mb_x, mb_y);
#else
	config_avc_sh_register_legacy(s, sh, cur_pps, cur_sps, mb_x, mb_y);
#endif
}

static void init_decode_mb_number(struct h264_dec_ctx *s)
{
	if(s->sh.first_mb_in_slice == 0)
		write_reg(s->regs_base + CORRECT_DECODE_MB_NUMBER_REG,
			s->sh.first_mb_in_slice, s->fp_reg);
}

static void config_weight_pred_list(struct h264_dec_ctx *s,
	struct h264_slice_header* sh, int list, int comp)
{
	int i;
	struct reg_avc_weight_pred avc_wp = {0};
	u32* pVal;
	int base_addr = (list == 0) ? 0 : 96;
	int num_ref = sh->num_ref_idx[list];

	pVal = (u32*)&avc_wp;

	for (i = 0; i < 32; i++) {
#ifndef AIC_VE_DRV_V10
		avc_wp.avc_weight_pred_access = 1;
		avc_wp.avc_weight_pred_write_enable = 1;
#endif
		avc_wp.weight_pred_addr = base_addr + 32*comp + i;
		if (i < num_ref) {
			avc_wp.weight = sh->pwt.wp_weight[list][i][comp];
			avc_wp.offset = sh->pwt.wp_offset[list][i][comp];
		} else {
			avc_wp.weight = 1;
			avc_wp.offset = 0;
		}
		write_reg(s->regs_base + AVC_WEIGHT_PRED_REGISTER, *pVal, s->fp_reg);
	}
}

static void config_weight_pred_para(struct h264_dec_ctx *s)
{
	int comp;
	struct h264_slice_header* sh = &s->sh;

	if(s->fp_reg)
		fprintf(s->fp_reg, "// config weighted pred\n");

	for(comp = 0; comp < 3; comp++) {
		config_weight_pred_list(s, sh, 0, comp);
	}

	for(comp = 0; comp < 3; comp++) {
		config_weight_pred_list(s, sh, 1, comp);
	}
}

static void config_quant_matrix(struct h264_dec_ctx *s)
{
	struct h264_pps_info* cur_pps = s->pps_buffers[s->active_pps_id];
	struct reg_avc_scaling_matrix avc_scale_matrix = {0};
	u32* pVal;
	int i, j;

	if(s->fp_reg)
		fprintf(s->fp_reg, "// config quant matrix\n");

	pVal = (u32*)&avc_scale_matrix;

	avc_scale_matrix.matrix_access = 1;
	avc_scale_matrix.write_enable = 1;
	//4x4
	for (i = 0; i<6; i++) {
		avc_scale_matrix.matrix_addr = i;
		for (j = 0; j<16; j++) {
			avc_scale_matrix.matrix_addr = i * 16 + j;
			avc_scale_matrix.scaling_matrix_data =
				cur_pps->scaling_matrix4[i][j];
			write_reg(s->regs_base + AVC_SCALING_MATRIX_REG, *pVal, s->fp_reg);
		}
	}

	//8x8
	for (i = 0; i<2; i++) {
		avc_scale_matrix.matrix_addr = i + 6;
		for (j = 0; j<64; j++) {
			avc_scale_matrix.matrix_addr = 96 + i * 64 + j;
			avc_scale_matrix.scaling_matrix_data =
				cur_pps->scaling_matrix8[i][j];
			write_reg(s->regs_base + AVC_SCALING_MATRIX_REG, *pVal, s->fp_reg);
		}
	}

	write_reg(s->regs_base + AVC_SCALING_MATRIX_REG, 0, s->fp_reg);
}

static void config_reflist_entry(struct h264_dec_ctx *s,
	struct h264_slice_header* sh, int i)
{
	struct reg_avc_ref_list avc_ref_list = {0};
	u32* pVal;
	struct h264_picture* pic = NULL;

	pVal = (u32*)&avc_ref_list;

	avc_ref_list.ref_idx_rw = 1;
	avc_ref_list.ref_idx_we = 1;
	avc_ref_list.ref_idx = i;

	if (i < sh->num_ref_idx[0] &&
		(sh->slice_type == H264_SLICE_P || sh->slice_type == H264_SLICE_B)) {
		pic = s->frame_info.ref_list[0][i].parent;

		if (pic) {
			avc_ref_list.buf_idx_list0 = pic->buf_idx;
		} else {
			logw("ref idx maybe error");
			avc_ref_list.buf_idx_list0 = 0;
		}

		avc_ref_list.field_sel_list0 =
			(s->frame_info.ref_list[0][i].refrence == PICT_BOTTOM_FIELD);
	}

	if(i < sh->num_ref_idx[1] && sh->slice_type == H264_SLICE_B) {
		pic = s->frame_info.ref_list[1][i].parent;
		if (pic) {
			avc_ref_list.buf_idx_list1 = pic->buf_idx;
		} else {
			logw("ref idx maybe error");
			avc_ref_list.buf_idx_list1 = 0;
		}

		avc_ref_list.field_sel_list1 =
			(s->frame_info.ref_list[1][i].refrence == PICT_BOTTOM_FIELD);
	}

	write_reg(s->regs_base + AVC_REF_LIST_REGISTER, *pVal, s->fp_reg);
}

static void config_reflist(struct h264_dec_ctx *s)
{
	struct h264_slice_header* sh = &s->sh;
	int i;
	int max_ref = MAX(sh->num_ref_idx[0], sh->num_ref_idx[1]);

	if(s->fp_reg)
		fprintf(s->fp_reg, "// config reflist\n");

	for (i = 0; i < max_ref; i++) {
		config_reflist_entry(s, sh, i);
	}

	write_reg(s->regs_base + AVC_REF_LIST_REGISTER, 0, s->fp_reg);
}

#ifdef AIC_VE_DRV_V10
static void write_frame_info_v10(struct h264_dec_ctx *s,
	struct reg_avc_buf_info* avc_buf_info,
	u32 content)
{
	u32* buf_info = (u32*)avc_buf_info;
	write_reg(s->regs_base + AVC_BUF_INFO_REGISTER, *buf_info, s->fp_reg);
	write_reg(s->regs_base + AVC_BUF_INFO_CONTENT_REGISTER, content, s->fp_reg);
}
#else
static void write_frame_info_legacy(struct h264_dec_ctx *s,
	struct reg_avc_buf_info* avc_buf_info,
	u32 content)
{
	u32* buf_info = (u32*)avc_buf_info;
	write_reg(s->regs_base + AVC_BUF_INFO_CONTENT_REGISTER, content, s->fp_reg);
	write_reg(s->regs_base + AVC_BUF_INFO_REGISTER, *buf_info, s->fp_reg);
}
#endif

static void config_frame_poc(struct h264_dec_ctx *s,
	struct h264_picture* pic, int field)
{
	struct reg_avc_buf_info avc_buf_info = {0};
	u32 content = pic->field_poc[field];

	avc_buf_info.buf_idx = pic->buf_idx;
	avc_buf_info.content_select = field;
#ifdef AIC_VE_DRV_V10
	avc_buf_info.curr_frame_idx = s->frame_info.cur_pic_ptr->buf_idx;
	avc_buf_info.buf_info_rw = 1;
	write_frame_info_v10(s, &avc_buf_info, content);
#else
	avc_buf_info.buf_info_access = 1;
	avc_buf_info.buf_info_write_en = 1;
	write_frame_info_legacy(s, &avc_buf_info, content);
#endif
}

static void config_frame_struct(struct h264_dec_ctx *s,
	struct h264_picture* pic, struct frame_struct_ref_info* frm_info)
{
	struct reg_avc_buf_info avc_buf_info = {0};
	u32* ptr_tmp = (u32*)frm_info;

	avc_buf_info.buf_idx = pic->buf_idx;
	avc_buf_info.content_select = 2;

#ifdef AIC_VE_DRV_V10
	avc_buf_info.curr_frame_idx = s->frame_info.cur_pic_ptr->buf_idx;
	avc_buf_info.buf_info_rw = 1;
	write_frame_info_v10(s, &avc_buf_info, *ptr_tmp);
#else
	avc_buf_info.buf_info_access = 1;
	avc_buf_info.buf_info_write_en = 1;
	write_frame_info_legacy(s, &avc_buf_info, *ptr_tmp);
#endif
}

static void config_col_addr(struct h264_dec_ctx *s,
	struct h264_picture* pic, int field)
{
	struct reg_avc_buf_info avc_buf_info = {0};
	u32 content = (field == 0) ? pic->top_field_col_addr : pic->bot_field_col_addr;
	int select = (field == 0) ? 5 : 6;

	avc_buf_info.content_select = select;
	avc_buf_info.buf_idx = pic->buf_idx;
#ifdef AIC_VE_DRV_V10
	avc_buf_info.curr_frame_idx = s->frame_info.cur_pic_ptr->buf_idx;
	avc_buf_info.buf_info_rw = 1;
	write_frame_info_v10(s, &avc_buf_info, content);
#else
	avc_buf_info.buf_info_access = 1;
	avc_buf_info.buf_info_write_en = 1;
	write_frame_info_legacy(s, &avc_buf_info, content);
#endif
}

static void config_frame_info_frame(struct h264_dec_ctx *s,
	struct h264_picture* pic)
{
	struct frame_struct_ref_info frm_info = {0};

	config_frame_poc(s, pic, 0);
	config_frame_poc(s, pic, 1);

	frm_info.frm_struct = s->sh.mbaff_frame ? 2 : 0;
	frm_info.top_ref_type = frm_info.bot_ref_type = s->nal_ref_idc ? 0: 2;
	config_frame_struct(s, pic, &frm_info);
}

static void config_frame_info_top_field(struct h264_dec_ctx *s,
	struct h264_picture* pic)
{
	struct frame_struct_ref_info frm_info = {0};

	config_frame_poc(s, pic, 0);

	frm_info.top_ref_type = s->nal_ref_idc ? 0: 2;
	frm_info.frm_struct = 1;
	config_frame_struct(s, pic, &frm_info);
}

static void config_frame_info_bot_field(struct h264_dec_ctx *s,
	struct h264_picture* pic)
{
	struct frame_struct_ref_info frm_info = {0};

	config_frame_poc(s, pic, 1);

	frm_info.bot_ref_type = s->nal_ref_idc ? 0: 2;
	frm_info.frm_struct = 1;
	config_frame_struct(s, pic, &frm_info);
}

static void config_frame_info(struct h264_dec_ctx *s, struct h264_picture* pic)
{
	logd("s->picture_structure: %d", s->picture_structure);

	if(s->picture_structure == PICT_FRAME) {
		config_frame_info_frame(s, pic);
	} else if(s->picture_structure == PICT_TOP_FIELD) {
		config_frame_info_top_field(s, pic);
	} else if(s->picture_structure == PICT_BOTTOM_FIELD) {
		config_frame_info_bot_field(s, pic);
	}

	config_col_addr(s, pic, 0);
	config_col_addr(s, pic, 1);
}

struct frame_info {
	int used;
	int buf_idx;
	int field_poc[2];
	int frame_stucture;
	int top_ref_type;
	int bot_ref_type;
};

static int get_ref_type(struct h264_picture* pic, int is_bottom_field)
{
	if(pic->nal_ref_idc[is_bottom_field] == 0)
		return 2;
	return pic->long_ref ? 1: 0;
}

static void collect_ref_frame_info(struct h264_dec_ctx *s,
	struct frame_info* frame_info, int* valid_frame, int* valid_frame_num)
{
	int i, list;
	struct h264_picture* pic = NULL;

	memset(frame_info, 0, 32 * sizeof(struct frame_info));
	*valid_frame_num = 0;

	logd("list_count: %d, num_ref: %d", s->sh.list_count, s->sh.num_ref_idx[0]);

	for(list = 0; list < s->sh.list_count; list++) {
		for(i = 0; i < s->sh.num_ref_idx[list]; i++) {
			int buf_idx = 0;

			pic = s->frame_info.ref_list[list][i].parent;
			if (pic) {
				buf_idx = pic->buf_idx;
				frame_info[buf_idx].buf_idx = buf_idx;

				if(pic->refrence == PICT_FRAME) {
					frame_info[buf_idx].field_poc[0] = pic->field_poc[0];
					frame_info[buf_idx].field_poc[1] = pic->field_poc[1];
					frame_info[buf_idx].frame_stucture = 1;

					if(pic->picture_structure == PICT_FRAME) {
						frame_info[buf_idx].frame_stucture =
							pic->mbaff_frame ? 2: 0;
					}

					frame_info[buf_idx].top_ref_type = get_ref_type(pic, 0);
					frame_info[buf_idx].bot_ref_type = get_ref_type(pic, 1);
				} else if(pic->refrence == PICT_TOP_FIELD) {
					frame_info[buf_idx].field_poc[0] = pic->field_poc[0];
					frame_info[buf_idx].frame_stucture = 1;
					frame_info[buf_idx].top_ref_type = get_ref_type(pic, 0);
				} else if(pic->refrence == PICT_BOTTOM_FIELD) {
					frame_info[buf_idx].field_poc[1] = pic->field_poc[1];
					frame_info[buf_idx].frame_stucture = 1;
					frame_info[buf_idx].top_ref_type = get_ref_type(pic, 1);
				}
			} else {
				logw("ref list maybe error");
				frame_info[0].field_poc[0] = 0;
				frame_info[0].field_poc[1] = 0;
				frame_info[0].frame_stucture = 0;
				frame_info[0].top_ref_type = 0;
				frame_info[0].bot_ref_type = 0;
			}

			valid_frame[*valid_frame_num] = buf_idx;
			if(frame_info[buf_idx].used == 0)
				(*valid_frame_num)++;
			frame_info[buf_idx].used = 1;
		}
	}
}

static void config_single_ref_frame(struct h264_dec_ctx *s,
	struct frame_info* frame_info, int buf_idx)
{
	struct frame_struct_ref_info frm_info = {0};
	struct h264_picture* pic = &s->frame_info.picture[buf_idx];

	config_frame_poc(s, pic, 0);
	config_frame_poc(s, pic, 1);

	frm_info.frm_struct = frame_info[buf_idx].frame_stucture;
	frm_info.top_ref_type = frame_info[buf_idx].top_ref_type;
	frm_info.bot_ref_type = frame_info[buf_idx].bot_ref_type;
	config_frame_struct(s, pic, &frm_info);

	config_col_addr(s, pic, 0);
	config_col_addr(s, pic, 1);
}

static void config_refrence_frame_info(struct h264_dec_ctx *s)
{
	int i;
	struct frame_info frame_info[32];
	int valid_frame[32] = {0};
	int valid_frame_num = 0;

	collect_ref_frame_info(s, frame_info, valid_frame, &valid_frame_num);

	logd("valid_frame_num: %d", valid_frame_num);

	for(i = 0; i < valid_frame_num; i++) {
		config_single_ref_frame(s, frame_info, valid_frame[i]);
	}
}

/* ************** framebuffer data struct ********
    |-------------------------------------------------|
    |  top field poc/ frame poc (32bit)               |
    |-------------------------------------------------|
    |  bottom field poc (32 bit)                      |
    |-------------------------------------------------|
    |    frame_struct_ref_info (32bit)                |
    |-------------------------------------------------|
    | top filed/frame motion vector collocated info   |
    |-------------------------------------------------|
    | bottom field motion vector collocated info      |
    |-------------------------------------------------|
*/
static void config_framebuffer_info(struct h264_dec_ctx *s)
{
	if(s->fp_reg)
		fprintf(s->fp_reg, "// config framebuffer info\n");

	config_frame_info(s, s->frame_info.cur_pic_ptr);
	config_refrence_frame_info(s);
}

static void config_picture_info(struct h264_dec_ctx *s)
{
	int i;
	int width = 0, height = 0, stride = 0;
	u32* ptr_tmp = NULL;
	u32 phy_addr_offset[3] = {0, 0, 0};
	struct h264_picture* pic = NULL;
	struct h264_picture* cur_pic = s->frame_info.cur_pic_ptr;
	struct frame_format_reg frm_format = {0};
	struct frame_size_reg frm_size = {0};

	width = s->width;
	height = s->height;

	if(s->fp_reg)
		fprintf(s->fp_reg, "// config picture info\n");

	if(s->pix_format == MPP_FMT_YUV420P ||
		s->pix_format == MPP_FMT_NV12 ||
		s->pix_format == MPP_FMT_NV21)
		frm_format.color_mode = 0;
	else
		frm_format.color_mode = 4;

	if (s->max_width)
		stride = s->width;
	else
		stride = cur_pic->frame->mpp_frame.buf.stride[0];

	frm_format.cbcr_interleaved = (s->pix_format == MPP_FMT_NV12) ||
		(s->pix_format == MPP_FMT_NV21);

	phy_addr_offset[0] = s->decoder.output_y *
		cur_pic->frame->mpp_frame.buf.stride[0] + s->decoder.output_x;

	if ((s->pix_format == MPP_FMT_NV12) || (s->pix_format == MPP_FMT_NV21)) {
		phy_addr_offset[1] = s->decoder.output_y *
			cur_pic->frame->mpp_frame.buf.stride[1] / 2 +
			s->decoder.output_x;
	} else {
		phy_addr_offset[1] = s->decoder.output_y *
			cur_pic->frame->mpp_frame.buf.stride[1] / 2 +
			s->decoder.output_x / 2;
		phy_addr_offset[2] = s->decoder.output_y *
			cur_pic->frame->mpp_frame.buf.stride[2] / 2 +
			s->decoder.output_x / 2;
	}

	for(i = 0; i < s->frame_info.max_valid_frame_num; i++) {
		pic = &s->frame_info.picture[i];
		if(pic->frame) {
			if (s->decoder.rotmir_flag && i == cur_pic->rotmir_idx) {
				frm_size.pic_xsize = s->rotmir_width;
				frm_size.pic_ysize = s->rotmir_height;
				frm_format.stride = s->rotmir_stride;
			} else {
				frm_size.pic_xsize = width;
				frm_size.pic_ysize = height;
				frm_format.stride = stride;
			}
			ptr_tmp = (u32*)&frm_format;
			write_reg(s->regs_base + FRAME_FORMAT_REG(i), *ptr_tmp, s->fp_reg);
			ptr_tmp = (u32*)&frm_size;
			write_reg(s->regs_base + FRAME_SIZE_REG(i), *ptr_tmp, s->fp_reg);
			write_reg(s->regs_base + FRAME_YADDR_REG(i),
				pic->frame->phy_addr[0] + phy_addr_offset[0], s->fp_reg);
			write_reg(s->regs_base + FRAME_CBADDR_REG(i),
				pic->frame->phy_addr[1] + phy_addr_offset[1], s->fp_reg);
			write_reg(s->regs_base + FRAME_CRADDR_REG(i),
				pic->frame->phy_addr[2] + phy_addr_offset[2], s->fp_reg);
		}
	}

#ifndef AIC_VE_DRV_V10
	int cur_frame_idx = s->frame_info.cur_pic_ptr->buf_idx;
	write_reg(s->regs_base + PIC_INFO_WRITE_END_REG, 0, s->fp_reg);
	write_reg(s->regs_base + GLB_CUR_FRM_IDX_REG, cur_frame_idx, s->fp_reg);
#endif
}

static void config_mc_register(struct h264_dec_ctx *s)
{
	int logwd_y, logwd_c;
	struct h264_pps_info* cur_pps = s->pps_buffers[s->active_pps_id];

	if(s->fp_reg)
		fprintf(s->fp_reg, "// config mc reg\n");

	write_reg(s->regs_base + MC_DMA_MODE_REG, 0, s->fp_reg);

	int implicited_en = (s->sh.slice_type == H264_SLICE_B) &&
		(cur_pps->weighted_bipred_flag == 2);
	int weighted_pred_en = (s->sh.slice_type == H264_SLICE_P &&
		cur_pps->weighted_pred_flag) ||
		((s->sh.slice_type == H264_SLICE_B) &&
		cur_pps->weighted_bipred_flag);

	write_reg(s->regs_base + MC_WP_EN_REG,
		weighted_pred_en << 1 | implicited_en, s->fp_reg);

	if((s->sh.slice_type == H264_SLICE_B) &&
		(cur_pps->weighted_bipred_flag == 2)) {
		logwd_c = logwd_y = 5;
	} else {
		logwd_c = s->sh.pwt.chroma_log2_weight_denom;
		logwd_y = s->sh.pwt.luma_log2_weight_denom;
	}
	write_reg(s->regs_base + MC_WP_LOGWD_REG, logwd_c << 3 | logwd_y,
		s->fp_reg);
}

static void config_dblk_register(struct h264_dec_ctx *s)
{
	struct h264_sps_info* cur_sps = s->sps_buffers[s->active_sps_id];
	struct h264_picture* cur_pic = s->frame_info.cur_pic_ptr;
	u32 *ptr_tmp = NULL;
	struct reg_dec_config dec_config = {0};

	if(s->fp_reg)
		fprintf(s->fp_reg, "// config dblk reg\n");

	int tmp = (s->sh.mbaff_frame << 2) |
		(s->sh.field_pic_flag << 1) |
		s->sh.bottom_field_flag;
	write_reg(s->regs_base + DBLK_PIC_TYPE_REG, tmp, s->fp_reg);

	write_reg(s->regs_base + DBLK_PIC_SIZE_REG,
		(s->width << 16) | s->height, s->fp_reg);
	write_reg(s->regs_base + DBLK_EN_REG, 1, s->fp_reg);
	write_reg(s->regs_base + DBLK_BUF_Y_REG,
		s->frame_info.dblk_y_buf->phy_addr, s->fp_reg);
	write_reg(s->regs_base + DBLK_BUF_C_REG,
		s->frame_info.dblk_c_buf->phy_addr, s->fp_reg);

	dec_config.dec_chroma_idc = !cur_sps->chroma_format_idc;
	dec_config.dec_luma_only = cur_sps->chroma_format_idc == 0;
	dec_config.dec_wr_en = 1;
	dec_config.uv_interleave = (s->pix_format == MPP_FMT_NV12) ||
		(s->pix_format == MPP_FMT_NV21);
	dec_config.uv_alternative = s->pix_format == MPP_FMT_NV21;
	ptr_tmp = (u32*)&dec_config;
	write_reg(s->regs_base + DEC_CONFIG_REG, *ptr_tmp, s->fp_reg);

	write_reg(s->regs_base + DEC_FRAME_IDX_REG, cur_pic->buf_idx, s->fp_reg);
}

static void avc_reset(struct h264_dec_ctx *s)
{
#ifdef AIC_VE_DRV_V10
	if(s->fp_reg)
		fprintf(s->fp_reg, "// reset avc\n");

	write_reg(s->regs_base + AVC_RESET_REG, 1, s->fp_reg);

	// wait until reset finish
	while(read_reg(s->regs_base + AVC_RESET_REG)) {
	};
#endif
}

static void config_bitstream(struct h264_dec_ctx *s)
{
	u32 end_addr = s->curr_packet->phy_base + s->curr_packet->phy_size - 1;
	u32 bit_offset = s->curr_packet->phy_offset * 8 + s->bit_offset;
	u32 bit_length = s->curr_packet->size * 8 - s->bit_offset;
#ifdef SW_SEARCH_START_CODE_EN
	bit_length = s->cur_slice_bit_len;
#endif

	if (s->fp_reg)
		fprintf(s->fp_reg, "// config bitstream\n");
#ifndef AIC_VE_DRV_V10
	write_reg(s->regs_base + VLD_CTRL_REG, 3, s->fp_reg);
#endif
	write_reg(s->regs_base + VLD_DATA_START_ADDR_REG,
		s->curr_packet->phy_base, s->fp_reg);
	write_reg(s->regs_base + VLD_DATA_END_ADDR_REG, end_addr, s->fp_reg);
	write_reg(s->regs_base + VLD_BIT_OFFSET_REG, bit_offset, s->fp_reg);
	write_reg(s->regs_base + VLD_DATA_LEN_REG, bit_length, s->fp_reg);
	write_reg(s->regs_base + VLD_DATA_VALID_REG, 0x80000003, s->fp_reg);
}

static void clear_interrupt_register(struct h264_dec_ctx *s)
{
#ifdef AIC_VE_DRV_V10
	write_reg(s->regs_base + VE_STATUS_REG, 7 << 16, s->fp_reg);
#else
	write_reg(s->regs_base + GLB_INT_REG, 0x07, s->fp_reg);
	write_reg(s->regs_base + GLB_STATUS_REG, 0x37, s->fp_reg);
#endif
}

static void config_internal_memory(struct h264_dec_ctx *s)
{
	if (s->fp_reg)
		fprintf(s->fp_reg, "// config internal memory\n");
	write_reg(s->regs_base + MB_COL_BUF_ADDR_REG,
		s->frame_info.mb_col_info_buf->phy_addr, s->fp_reg);
	write_reg(s->regs_base + MBINFO_BUF_ADDR_REG,
		s->frame_info.mb_info_buf->phy_addr, s->fp_reg);
	write_reg(s->regs_base + MB_RECON_BASE_ADDR_REG,
		s->frame_info.intrap_buf->phy_addr, s->fp_reg);
}


static void config_pp_register(struct h264_dec_ctx *s)
{
#ifndef AIC_VE_DRV_V10
	int rotate = MPP_ROTATION_GET(s->decoder.rotmir_flag);
	int flip_v = MPP_FLIP_V_GET(s->decoder.rotmir_flag);
	int flip_h = MPP_FLIP_H_GET(s->decoder.rotmir_flag);
	struct reg_pp_ctrl pp_ctrl = {0};
	uint32_t *pVal;

	if (s->fp_reg) {
		fprintf(s->fp_reg, "// config pp frame idx\n");
	}

	if (rotate != MPP_ROTATION_0 || flip_h || flip_v) {
		pp_ctrl.rotmir_en = 1;
		if (rotate == MPP_ROTATION_90) {
			pp_ctrl.rotate = 3;
		} else if (rotate == MPP_ROTATION_180) {
			pp_ctrl.rotate = 2;
		} else if (rotate == MPP_ROTATION_270) {
			pp_ctrl.rotate = 1;
		}
	}

	pp_ctrl.mirror = (flip_v ? 1 : 0) | (flip_h ? 2 : 0);

	pp_ctrl.uv_interleave = (s->pix_format == MPP_FMT_NV12) ||
				(s->pix_format == MPP_FMT_NV21);
	pp_ctrl.uv_alter = (s->pix_format == MPP_FMT_NV21);

	pVal = (uint32_t *)&pp_ctrl;
	write_reg(s->regs_base + PP_CTRL_REG, *pVal, s->fp_reg);

	if (s->decoder.rotmir_flag && s->frame_info.cur_pic_ptr->rotmir_idx >= 0) {
		write_reg(s->regs_base + PP_FRAME_IDX_REG, s->frame_info.cur_pic_ptr->rotmir_idx, s->fp_reg);
	} else {
		write_reg(s->regs_base + PP_FRAME_IDX_REG, s->frame_info.cur_pic_ptr->buf_idx, s->fp_reg);
	}
#endif
}


static void config_avc_ctrl(struct h264_dec_ctx *s)
{
#ifdef AIC_VE_DRV_V10
	struct reg_avc_ctrl avc_ctrl = {0};
	u32 *pval;

	if (s->fp_reg)
		fprintf(s->fp_reg, "// slice start\n");
	avc_ctrl.stcd_detect_en = 1;
	avc_ctrl.eptb_detection = 1;
	avc_ctrl.bit_request_int_enable = 1;
	avc_ctrl.dec_error_int_enable = 1;
	avc_ctrl.dec_finish_int_enable = 1;
	avc_ctrl.slice_start = 1;
	pval = (u32*)(&avc_ctrl);
	write_reg(s->regs_base + AVC_CTRL_REG, *pval, s->fp_reg);
#else
	write_reg(s->regs_base + GLB_INT_REG, 0x07, s->fp_reg);
	write_reg(s->regs_base + GLB_CTRL_REG, 0x2, s->fp_reg);
#endif
}

#ifndef AIC_VE_DRV_V10
static int config_cache(struct h264_dec_ctx *s)
{
	u32 *pVal = NULL;
	struct h264_picture* pic = NULL;
	struct reg_cache_config cache_cfg = { 0 };

	if (s->sh.slice_type != H264_SLICE_P && s->sh.slice_type != H264_SLICE_B)
		return 0;

	// not support cache in old version
	if (s->ve_version < 0x501 || s->ve_version == 0x30000)
		return 0;
	// cache refresh
	write_reg(s->regs_base + CACHE_CTRL_REG, 0, s->fp_reg);
	while(read_reg(s->regs_base + CACHE_CTRL_REG) & 0x10) {
		usleep(10);
	}

	// if the reference frame is missing(ref list error), decode without
	// the cache instead of configuring it with a bogus frame index
	pic = s->frame_info.ref_list[0][0].parent;
	if (!pic) {
		loge("ref idx maybe error, list 0");
		return -1;
	}
	cache_cfg.cache_frame_idx0 = pic->buf_idx;
	if (s->sh.slice_type == H264_SLICE_B) {
		pic = s->frame_info.ref_list[1][0].parent;
		if (!pic) {
			loge("ref idx maybe error, list 1");
			return -1;
		}
		cache_cfg.cache_frame_idx1 = pic->buf_idx;
	}

	// config cache
	if (s->sh.slice_type == H264_SLICE_P) {
		write_reg(s->regs_base + CACHE_SIZE_REG, SINGLE_CACHE_SIZE, s->fp_reg);
	} else {
		write_reg(s->regs_base + CACHE_SIZE_REG, DUAL_CACHE_SIZE, s->fp_reg);
	}
	write_reg(s->regs_base + CACHE_BUF_SIZE_REG, CACHE_BUF_SIZE, s->fp_reg);

	if ((s->pix_format == MPP_FMT_NV12 || s->pix_format == MPP_FMT_NV21))
		cache_cfg.cache_cbcr_inter = 1;
	cache_cfg.cache_page_merge = CACHE_MERGE;
	cache_cfg.cache_dual_mode = (s->sh.slice_type == H264_SLICE_B);

	pVal = (u32*)&cache_cfg;
	write_reg(s->regs_base + CACHE_CFG_REG, *pVal, s->fp_reg);
	write_reg(s->regs_base + CACHE_CTRL_REG, 1, s->fp_reg);
	while((read_reg(s->regs_base + CACHE_CTRL_REG) & 0x20) != 0x20) {
		usleep(10);
	}

	return 0;
}
#endif

static void avc_show_detail_error(struct h264_dec_ctx *s, u32 status)
{
	u32 detail = read_reg(s->regs_base + VE_DETAIL_STATUS_REG);
	u32 busy = detail & 0x1FF;
	const char *err_type = "";

	/* bits [31:28]: error_case — same layout in V1 and V2 */
	if (detail & (1u << 31))
		err_type = "bitstream_error";
	else if (detail & (1u << 30))
		err_type = "coeff_error";
	else if (detail & (1u << 29))
		err_type = "mb_header_error";
	else if (detail & (1u << 28))
		err_type = "mb_prefix_error";

	if (err_type[0])
		loge("  error_type: %s (detail: 0x%08x)", err_type, detail);
	else
		loge("  error_type: unknown (detail: 0x%08x)", detail);

	if (busy)
		loge("  sub-module busy: vld_rdma=%d vld=%d intram=%d mvp=%d "
			"iqidct=%d intrap=%d mcr=%d irec=%d dblk=%d",
			busy & 1, (busy >> 1) & 1, (busy >> 2) & 1,
			(busy >> 3) & 1, (busy >> 4) & 1, (busy >> 5) & 1,
			(busy >> 6) & 1, (busy >> 7) & 1, (busy >> 8) & 1);
}

static int check_decode_status(struct h264_dec_ctx *s, u32 status)
{
	const char name[3][64] = {"P", "B", "I"};
	struct h264_picture* cur_pic = s->frame_info.cur_pic_ptr;

	logi("%p, %s slice, cycle: %d", s, name[s->sh.slice_type],
		read_reg(s->regs_base + CYCLES_REG));
	s->decode_mb_num = read_reg(s->regs_base + CORRECT_DECODE_MB_NUMBER_REG);

	if (status & AVC_ERROR) {
		loge("%s slice(poc: %d, slice_num: %d) decode error, status: %x",
			name[s->sh.slice_type], cur_pic->field_poc[0], s->cur_slice_num, status);
		avc_show_detail_error(s, status);
		return -1;
	} else if (status & AVC_BIT_REQ) {
		logw("bit request");
		return -1;
	} else if (status & AVC_FINISH) {
		if (status & (~AVC_FINISH)) {
			// the status will be 0x10100 in multi-slice case.
			// it is not error, so we cannot reset avc module here.
			// if the data is not enough to decode the whole picture,
			// we can justice frame error from first_mb in next slice header.
		}
		logi("finish, cur pic top poc: %d, bot poc: %d, buf_idx: %d, "
			"nal_ref_idc: %d",
			cur_pic->field_poc[0], cur_pic->field_poc[1],
			cur_pic->buf_idx, s->nal_ref_idc);
		return 0;
	}

	logw("unkown error, status: %x", status);
	return -1;
}

static void get_ve_version(struct h264_dec_ctx *s)
{
	s->ve_version = read_reg(s->regs_base + 0xfc);
}

int decode_slice(struct h264_dec_ctx *s)
{
	int ret = 0;
	u32 status = 0;
#ifdef H264_DEC_PERF_STAT
	long long hw_t0 = 0;
#endif
	struct h264_picture* cur_pic = s->frame_info.cur_pic_ptr;
	struct h264_pps_info* cur_pps = s->pps_buffers[s->active_pps_id];

	if (ve_get_client() < 0) {
		return -1;
	}
	if(s->avc_start) {
		ve_config_ve_top_reg(s);
		avc_reset(s);
		s->avc_start = 0;
	} else {
		ve_reset_pic_info_reg(s);
	}
	logi("s->cur_slice_num: %d", s->cur_slice_num);
	get_ve_version(s);
	init_decode_mb_number(s);
	enable_irq(s);
	clear_interrupt_register(s);

	config_sps(s);
	config_avc_pps_register(s);
	config_avc_sh_register(s);

	if((s->sh.slice_type == H264_SLICE_P && cur_pps->weighted_pred_flag) ||
		(s->sh.slice_type == H264_SLICE_B && cur_pps->weighted_bipred_flag))
		config_weight_pred_para(s);

	config_quant_matrix(s);
	config_reflist(s);
	config_framebuffer_info(s);
	config_picture_info(s);
	config_dblk_register(s);
	config_mc_register(s);
	config_internal_memory(s);
#ifndef AIC_VE_DRV_V10
	if (config_cache(s) < 0) {
		loge("config cache error");
		ret = -1;
		goto error;
	}
#endif
	config_pp_register(s);
	config_avc_ctrl(s);
	config_bitstream(s);

#if H264_SLICE_TRACE
	slice_trace_record(s);
#endif

#ifdef H264_DEC_PERF_STAT
	hw_t0 = h264_perf_now_us();
#endif
	if (ve_wait_timeout(&status, 80) < 0) {
		loge("VE timeout, %s slice(poc: %d, slice_num: %d), AVC status: %x",
			s->sh.slice_type == H264_SLICE_I ? "I" :
			s->sh.slice_type == H264_SLICE_B ? "B" : "P",
			cur_pic->field_poc[0], s->cur_slice_num, status);
		logi("correct number: %d",
			read_reg(s->regs_base + CORRECT_DECODE_MB_NUMBER_REG));
		avc_show_detail_error(s, status);
#if H264_SLICE_TRACE
		slice_trace_dump(s);
		dump_regs(s);
#endif
		h264_check_state(s);
		fm_dump_state(s->decoder.fm);
		ve_reset();
		ret = -1;
		goto error;
	}

	s->slice_end_offset = read_reg(s->regs_base + VLD_BIT_OFFSET_REG) / 8 - s->curr_packet->phy_offset;
	ret = check_decode_status(s, status);
	if (ret == 0) {
#ifdef H264_DEC_PERF_STAT
		h264_perf_hw_add(s, s->sh.slice_type, h264_perf_now_us() - hw_t0);
#endif
		ve_put_client();
		return 0;
	}

error:
	cur_pic->frame->mpp_frame.flags |= FRAME_FLAG_ERROR;
	ve_put_client();
	s->avc_start = 1;
	s->error = H264_DECODER_ERROR_HARD;
	return ret;
}
