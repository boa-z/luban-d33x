/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <qi.xu@artinchip.com>
 *  Desc: h264 decoder interface
 *
 */

#define LOG_TAG "h264_decoder"
#include <stdlib.h>
#include <string.h>

#include "h264_decoder.h"
#include "h264_nal.h"
#include "ve.h"
#include "mpp_mem.h"
#include "mpp_log.h"

#ifdef H264_DEC_PERF_STAT

/* Report one successful slice's VE wait time. */
void h264_perf_hw_add(struct h264_dec_ctx *s, int type, unsigned long long hw_us)
{
	if (type < 0 || type >= H264_PERF_TYPES)
		type = H264_SLICE_P;

	s->perf[type].hw_us += hw_us;
	s->perf_frame_decoded = 1;
}

static void h264_dump_decode_perf(struct h264_dec_ctx *s)
{
	static const char *type_name[H264_PERF_TYPES] = {
		"P", "B", "I", "SP", "SI",
	};
	struct h264_perf_bucket *b;
	unsigned total = 0;
	int i;

	for (i = 0; i < H264_PERF_TYPES; i++)
		total += s->perf[i].count;

	if (!total) {
		printf("[perf] no frame recorded\n");
		return;
	}
	printf("type frames  VE_hw(us)  frame_total(us)\n");
	printf("---- ------  ----------  ---------------\n");
	for (i = 0; i < H264_PERF_TYPES; i++) {
		b = &s->perf[i];
		if (!b->count)
			continue;
		printf("%-4s %6u %11llu %15llu\n",
		       type_name[i], b->count,
		       b->hw_us / b->count, b->total_us / b->count);
	}
	printf("========================================\n");
}
#endif // H264_DEC_PERF_STAT

void h264_free_frame_buffer(struct h264_dec_ctx *s)
{
	if(s->decoder.fm)
		fm_destory(s->decoder.fm);

	if(s->frame_info.col_buf)
		ve_buffer_free(s->ve_buf_handle, s->frame_info.col_buf);
	if(s->frame_info.dblk_y_buf)
		ve_buffer_free(s->ve_buf_handle, s->frame_info.dblk_y_buf);
	if(s->frame_info.dblk_c_buf)
		ve_buffer_free(s->ve_buf_handle, s->frame_info.dblk_c_buf);
	if(s->frame_info.intrap_buf)
		ve_buffer_free(s->ve_buf_handle, s->frame_info.intrap_buf);
	if(s->frame_info.mb_info_buf)
		ve_buffer_free(s->ve_buf_handle, s->frame_info.mb_info_buf);
	if(s->frame_info.mb_col_info_buf)
		ve_buffer_free(s->ve_buf_handle, s->frame_info.mb_col_info_buf);
}

static int find_startcode(unsigned char* buf, int len)
{
	int i = 0;
	while(i + 2 < len) {
		if(buf[i] == 0 && buf[i+1]==0 && buf[i+2] == 1) {
			return i+3;
		}
		i++;
	}

	return i == len-2 ? -1 : 0;
}

static int find_next_startcode(unsigned char* buf, int total_len, int start_offset)
{
	int i = start_offset + 1;
	while (i + 2 < total_len) {
		if (buf[i] == 0 && buf[i+1] == 0 && buf[i+2] == 1) {
			return i;
		}
		if (i + 3 < total_len && buf[i] == 0 && buf[i+1] == 0
		    && buf[i+2] == 0 && buf[i+3] == 1) {
			return i;
		}
		i++;
	}

	return total_len;
}
static int process_extradata(struct h264_dec_ctx *s, unsigned char* buf, int len)
{
	int i, cnt, nal_size;
	const unsigned char* p = buf;
	if (buf[0] != 1) {
		loge("extradata is not avcc");
		return -1;
	}
	if (len < 7) {
		loge("avcc is too short");
		return -1;
	}

	// decode sps
	cnt = *(p+5) & 0x1f; // number of sps
	p+=6;
	for (i=0; i<cnt; i++) {
		nal_size = (p[0] << 8) | p[1];
		p += 2;
		init_read_bits(&s->gb, p, nal_size * 8, 1);
		skip_bits(&s->gb, 8); // nalu type
		if (h264_decode_sps(s)) {
			loge("decode sps failed");
			return -1;
		}
		p += nal_size;
	}

	// decode pps
	cnt = *(p++);
	for (i=0; i<cnt; i++) {
		nal_size = (p[0] << 8) | p[1];
		p += 2;
		logi("pps cnt: %d, nal_size: %d", cnt, nal_size);
		init_read_bits(&s->gb, p, nal_size * 8, 1);
		skip_bits(&s->gb, 8); // nalu type
		if (h264_decode_pps(s)) {
			loge("decode pps failed");
			return -1;
		}
		p += nal_size;
	}
	return 0;
}

static int strip_slice_trailing_zeros(unsigned char* buf, int start, int end)
{
	while (end > start && buf[end - 1] == 0x00)
		end--;
	return end;
}

/* Bytes consumed by the current NAL, including its start code. */
static int nal_consumed_bytes(struct h264_dec_ctx *s)
{
	return read_bits_count(&s->gb) / 8 + s->sc_byte_offset + s->remove_bytes;
}

/* Reset the reference and reorder state at an IDR picture. */
static void h264_reset_idr(struct h264_dec_ctx *s)
{
	int i;

	s->idr_pic_flag = 1;
	s->prev_frame_num = s->prev_frame_num_offset = 0;
	s->prev_poc_msb = 1 << 16;
	s->prev_poc_lsb = -1;
	render_all_delayed_frame(s);

	/* refresh reference frame */
	reference_refresh(s);
	/* every reference is gone: P/B pictures must wait for this IDR */
	s->idr_decoded = 0;
	s->next_output_poc = INT_MIN;
	for (i = 0; i < MAX_DELAYED_PIC_COUNT; i++)
		s->frame_info.last_pocs[i] = INT_MIN;
}

#ifdef SW_SEARCH_START_CODE_EN
/*
 * Locate the end of this slice in the packet and derive its bit length.
 * The first slice also fixes whether a picture carries several slices.
 */
static void h264_update_slice_range(struct h264_dec_ctx *s,
				    unsigned char *buf, int len,
				    int slice_header_bit_len, int *use_len)
{
	int next_start_code_offset = 0;
	int slice_data_end;

	if (s->detect == 0) {
		next_start_code_offset = find_next_startcode(buf, len,
							     s->sc_byte_offset);
		s->detect = 1;
		s->multi_slice = (next_start_code_offset == len) ? 0 : 1;
		*use_len = s->avcc ? len : next_start_code_offset;
	} else {
		*use_len = s->multi_slice == 0 ? len :
			   find_next_startcode(buf, len, s->sc_byte_offset);
	}

	slice_data_end = strip_slice_trailing_zeros(buf,
		s->sc_byte_offset + slice_header_bit_len / 8 + 1, *use_len);
	s->cur_slice_bit_len = (slice_data_end - s->sc_byte_offset) * 8 -
			       slice_header_bit_len - 8;
}
#endif

/* Release a B picture that is being dropped. */
static void h264_drop_b_slice(struct h264_dec_ctx *s)
{
	struct h264_picture *pic = s->frame_info.cur_pic_ptr;
	int rotmir_idx;

	if (!pic)
		return;

	rotmir_idx = pic->rotmir_idx;
	if (rotmir_idx >= 0 && s->frame_info.picture[rotmir_idx].frame) {
		fm_decoder_frame_to_render(s->decoder.fm,
			s->frame_info.picture[rotmir_idx].frame, 0);
		fm_decoder_put_frame(s->decoder.fm,
			s->frame_info.picture[rotmir_idx].frame);
		s->frame_info.picture[rotmir_idx].frame = NULL;
	}
	fm_decoder_frame_to_render(s->decoder.fm, pic->frame, 0);
	fm_decoder_put_frame(s->decoder.fm, pic->frame);
	pic->frame = NULL;
	pic->refrence = 0;
	s->frame_info.cur_pic_ptr = NULL;
}

static int picture_is_complete(struct h264_dec_ctx *s, int error_flag)
{
	return error_flag || s->decode_mb_num >= s->mbs_in_pic;
}

/* Decode one slice NAL and update the consumed range of the packet. */
static int h264_decode_slice_nalu(struct h264_dec_ctx *s, unsigned char *buf,
				  int len, int *use_len, int *error_flag)
{
	int ret;
#ifdef SW_SEARCH_START_CODE_EN
	int start_bit_offset = 0;
	int slice_header_bit_len = 0;

	start_bit_offset = read_bits_count(&s->gb);
#endif
	logd("decode slice");
	ret = h264_decode_slice_header(s);
	if (ret)
		return ret;

#ifdef SW_SEARCH_START_CODE_EN
	slice_header_bit_len = read_bits_count(&s->gb) - start_bit_offset;
	h264_update_slice_range(s, buf, len, slice_header_bit_len, use_len);
#endif

	/*
	 * An inter picture cannot be decoded before an IDR slice.
	 * Keep the picture pending and skip the VE until an IDR
	 * has been decoded; the whole picture is skipped, but a slice of the
	 * picture being decoded is never dropped (the slice types inside one
	 * picture may differ, e.g. I followed by P).
	 */
	if (s->sh.first_mb_in_slice == 0) {
		/* a new picture starts */
		s->drop_pic = 0;
		if (!s->idr_decoded && s->nal_unit_type != NAL_TYPE_IDR &&
		    s->sh.slice_type != H264_SLICE_I &&
		    s->sh.slice_type != H264_SLICE_SI) {
			s->drop_pic = 1;
			s->decode_mb_num = 0;	/* nothing was decoded */
			if (s->drop_inter_cnt < 3 ||
			    (s->drop_inter_cnt % 64) == 0)
				printf("drop %s picture before IDR (pkt %u), "
				       "wait for IDR\n",
				       s->sh.slice_type == H264_SLICE_B ? "B" : "P",
				       s->pkt_count);
			s->drop_inter_cnt++;
		}
	}
	if (s->drop_pic) {
		*use_len = len;
		return 0;	/* consume the slice, do not start the VE */
	}

	if (s->drop_b_frame_en && s->sh.slice_type == H264_SLICE_B &&
	    s->nal_ref_idc == 0 && s->picture_structure == PICT_FRAME) {
		if (s->sh.first_mb_in_slice == 0)
			s->dropping_b_frame = 1;
		if (s->dropping_b_frame && s->frame_info.cur_pic_ptr)
			h264_drop_b_slice(s);
	} else {
		s->dropping_b_frame = 0;
		ret = decode_slice(s);
		if (ret) {
			loge("decode_slice error, ret: %d", ret);
			*error_flag = 1;
			ret = DEC_ERR_NOT_SUPPORT;
		} else if (s->idr_pic_flag) {
			/* an IDR slice decoded ok: P/B pictures may be decoded
			 * again, no need to wait for the whole picture */
			s->idr_decoded = 1;
		}
	}

#ifndef SW_SEARCH_START_CODE_EN
	/* 3 is the start code prefix length (0x000001). */
	int slice_len = s->slice_end_offset - s->slice_offset - 3;
	*use_len = (slice_len >= len) ? len : slice_len;
#endif
	return ret;
}

/*
 * Bookkeeping after a slice/IDR NAL: POC history, reference marking and
 * display reordering. Returns 1 when the caller must stop with ret 0
 * (first field of a field pair).
 */
static int h264_finish_picture(struct h264_dec_ctx *s, int error_flag)
{
	s->prev_poc_lsb = s->sh.poc_lsb;
	s->prev_poc_msb = s->sh.poc_msb;
	s->prev_frame_num = s->sh.frame_num;
	s->prev_frame_num_offset = s->frame_num_offset;

	s->nal_ref_idc_pre = s->nal_ref_idc;
	if (picture_is_complete(s, error_flag) && s->nal_ref_idc)
		execute_ref_pic_marking(s);

	logd("s->first_field: %d", s->first_field);
	if (s->first_field == 1)
		return 1;	/* wait for the second field */

	if (picture_is_complete(s, error_flag) && s->frame_info.cur_pic_ptr)
		select_output_frame(s);

	return 0;
}

static int process_nalu(struct h264_dec_ctx *s, unsigned char* buf, int len, int *use_len)
{
	int ret = 0;
	int error_flag = 0;

	// remove startcode
	s->sc_byte_offset = s->avcc? 4: find_startcode(buf, len);
	if (s->sc_byte_offset < 0) {
		// cannot find startcode, skip it
		printf("SKIP packet: no startcode, avcc %d detect %d size %d\n",
		       s->avcc, s->detect, len);
		*use_len = len;
		return 0;
	}

	s->nal_ref_idc = buf[s->sc_byte_offset] & 0x60;
	s->nal_unit_type = buf[s->sc_byte_offset] & 0x1f;
	s->remove_bytes = 0;

	init_read_bits(&s->gb, buf+s->sc_byte_offset, (len-s->sc_byte_offset) * 8, 1);

	read_bits(&s->gb, 8); // nalu type

	s->idr_pic_flag = 0;
	switch(s->nal_unit_type) {
		case NAL_TYPE_IDR:
			logd("idr frame");
			h264_reset_idr(s);
			/* fall through */
		case NAL_TYPE_SLICE:
			ret = h264_decode_slice_nalu(s, buf, len, use_len,
						    &error_flag);
			if (ret)
				return ret;
			break;
		case NAL_TYPE_SPS: {
			logd("sps");
			ret = h264_decode_sps(s);
			if (ret) {
				s->error = H264_DECODER_ERROR_SPS;
			}
			*use_len = nal_consumed_bytes(s);
			break;
		}
		case NAL_TYPE_PPS: {
			logd("pps");
			ret = h264_decode_pps(s);
			if (ret) {
				s->error = H264_DECODER_ERROR_PPS;
			}
			*use_len = nal_consumed_bytes(s);
			break;
		}
		case NAL_TYPE_SEI: {
			read_bits(&s->gb, 8);//Payload type
			int size = read_bits(&s->gb, 8);//Payload size
			skip_bits(&s->gb, size * 8);
			read_bits(&s->gb, 8);
			*use_len = nal_consumed_bytes(s);
			break;
		}
		case NAL_TYPE_AUD: {
			read_bits(&s->gb, 8);
			*use_len = nal_consumed_bytes(s);
			break;
		}
		default:
			// maybe it will waste time here
			logd("SKIP nal: type %d avcc %d detect %d size %d\n",
			       s->nal_unit_type, s->avcc, s->detect, len);
			*use_len = nal_consumed_bytes(s) + 30;
			return 0;
	}

	if (s->nal_unit_type != NAL_TYPE_IDR &&
	    s->nal_unit_type != NAL_TYPE_SLICE)
		return ret;

	if (h264_finish_picture(s, error_flag))
		return 0;

	return ret;
}

int __h264_decode_init(struct mpp_decoder *ctx, struct decode_config *config)
{
	struct h264_dec_ctx *s = (struct h264_dec_ctx*)ctx;
#ifdef H264_DEC_PERF_STAT
	memset(s->perf, 0, sizeof(s->perf));
	s->perf_frame_decoded = 0;
#endif
	s->ve_buf_handle = ve_buffer_allocator_create(VE_BUFFER_TYPE_DMA);
	if (!s->ve_buf_handle) {
		loge("ve_buffer_allocator_create failed\n");
		return -1;
	}

	s->extra_frame_num = config->extra_frame_num;
	s->b_frames_max_num = MAX_B_FRAMES; // it is a test val

	struct packet_manager_init_cfg cfg = {0};
	cfg.buffer_size = config->bitstream_buffer_size;
	cfg.ve_buf_handle = s->ve_buf_handle;
	cfg.packet_count = config->packet_count;
	s->decoder.pm = pm_create(&cfg);

	s->pix_format = config->pix_fmt;
	if(config->pix_fmt != MPP_FMT_YUV420P && config->pix_fmt != MPP_FMT_NV12
		&& config->pix_fmt != MPP_FMT_NV21) {
		logw("unsupport pix format, force to yuv420p");
		s->pix_format = MPP_FMT_YUV420P;
	}

	return 0;
}

int __h264_decode_frame(struct mpp_decoder *ctx)
{
	logd("__h264_decode_frame");
	int ret = 0;
	struct h264_dec_ctx *s = (struct h264_dec_ctx*)ctx;
	s->slice_offset = 0;
#ifdef H264_DEC_PERF_STAT
	long long frame_t0 = 0;
#endif

	// 1. get a packet data
	s->curr_packet = pm_dequeue_ready_packet(s->decoder.pm);
	if(s->curr_packet == NULL) {
		loge("pm_dequeue_ready_packet error, ready_packet num: %d", pm_get_ready_packet_num(s->decoder.pm));
		return DEC_NO_READY_PACKET;
	}
	s->pkt_count++;
	s->error = H264_DECODER_ERROR_NONE;
	s->eos = s->curr_packet->flag & PACKET_FLAG_EOS;

	// 2. process extra data
	if(s->curr_packet->flag & PACKET_FLAG_EXTRA_DATA) {
		s->avcc = 1;
		s->detect = 1;
		ret = process_extradata(s, s->curr_packet->data, s->curr_packet->size);
		pm_enqueue_empty_packet(s->decoder.pm, s->curr_packet);
		return ret;
	}

#ifdef H264_DEC_PERF_STAT
	frame_t0 = h264_perf_now_us();
	s->perf_frame_decoded = 0;
#endif

	// 3. process this packet
	if (s->curr_packet->size <= 4) {
		printf("SKIP packet: too small, size %d\n",
		       (int)s->curr_packet->size);
	}
	while (s->slice_offset+4 < s->curr_packet->size) {
		int use_len = 0;
		unsigned char* pos = s->curr_packet->data + s->slice_offset;
		ret = process_nalu(s, s->curr_packet->data + s->slice_offset,
			s->curr_packet->size - s->slice_offset, &use_len);
		if (ret) {
			break;
		}

		if (s->avcc)
			use_len = ((uint32_t)pos[0]<<24 | (uint32_t)pos[1]<<16 |
				(uint32_t)pos[2] << 8 | (uint32_t)pos[3]) + 4;

		s->slice_offset += use_len;
		logi("s->slice_offset: %d, use_len: %d, packet size: %d\n",
			s->slice_offset, use_len, (int)s->curr_packet->size);
	}

	if(s->curr_packet->flag & PACKET_FLAG_EOS) {
		/*
		 * DEC_NO_EMPTY_FRAME is retryable: the packet is reclaimed below
		 * and processed again once the display side returns a frame.
		 * Flushing now would emit a delayed picture ahead of the picture
		 * that has not been decoded yet and flag it EOS; a consumer stops
		 * at the EOS frame, so the pending picture would never be
		 * delivered.
		 */
		if (s->error != H264_DECODER_ERROR_NOEMPTYFRAME) {
			render_all_delayed_frame(s);
		}
	}

	if (s->error == H264_DECODER_ERROR_NOEMPTYFRAME) {
		pm_reclaim_ready_packet(s->decoder.pm, s->curr_packet);
	} else {
		pm_enqueue_empty_packet(s->decoder.pm, s->curr_packet);
	}

#ifdef H264_DEC_PERF_STAT
	/* Count frames with >=1 decoded slice (skip extra-data/EOS/retries). */
	if (s->perf_frame_decoded) {
		int ftype = s->sh.slice_type;

		if (ftype < 0 || ftype > H264_SLICE_SI)
			ftype = H264_SLICE_P;
		s->perf[ftype].count++;
		s->perf[ftype].total_us += h264_perf_now_us() - frame_t0;
	}
#endif

	logd("__h264_decode_frame end");

	return ret;
}

int __h264_decode_destroy(struct mpp_decoder *ctx)
{
	int i;
	struct h264_dec_ctx *s = (struct h264_dec_ctx *)ctx;

	h264_free_frame_buffer(s);

	if(s->decoder.pm)
		pm_destroy(s->decoder.pm);

	if(s->ve_buf_handle)
		ve_buffer_allocator_destroy(s->ve_buf_handle);

	for(i=0; i<SPS_MAX_NUM; i++) {
		if(s->sps_buffers[i]) {
			mpp_free(s->sps_buffers[i]);
		}
	}

	for(i=0; i<PPS_MAX_NUM; i++) {
		if(s->pps_buffers[i]) {
			mpp_free(s->pps_buffers[i]);
		}
	}

	ve_close_device();

#ifdef H264_DEC_PERF_STAT
	h264_dump_decode_perf(s);
#endif

	if(s->fp_reg)
		fclose(s->fp_reg);

	mpp_free(s);
	return 0;
}

int __h264_decode_control(struct mpp_decoder *ctx, int cmd, void *param)
{
	struct h264_dec_ctx *s = (struct h264_dec_ctx *)ctx;
	struct mpp_size *max_resolution = NULL;

	switch (cmd) {
		case MPP_DEC_SET_MAX_RESOLUTION:
			max_resolution = (struct mpp_size*)param;
			s->max_width = max_resolution->width;
			s->max_height = max_resolution->height;
			return 0;
		case MPP_DEC_SET_NO_B_FRAME:
			s->no_b_frame = *((int*)param);
			break;
		case MPP_DEC_SET_DROP_B_FRAME:
			s->drop_b_frame_en = *((int*)param);
			break;
		case MPP_DEC_INIT_CMD_SET_ROT_FLIP_FLAG:
			s->decoder.rotmir_flag = *(int *)param;
			return 0;
		case MPP_DEC_SET_DECODE_ONE_FRAME:
			s->decode_one_frame = *(int *)param;
			break;
		default:
			break;
	}

	return 0;
}

int __h264_decode_reset(struct mpp_decoder *ctx)
{
	int i = 0;
	struct h264_dec_ctx *s = (struct h264_dec_ctx *)ctx;
	render_all_delayed_frame(s);
	// refresh reference frame
	reference_refresh(s);
	s->idr_decoded = 0;
	s->drop_pic = 0;
	s->dropping_b_frame = 0;
	//force reclaim all frame used by decoder avoid frame lost
	fm_decoder_reclaim_all_used_frame(s->decoder.fm);
	s->next_output_poc = INT_MIN;
	for (i = 0; i < MAX_DELAYED_PIC_COUNT; i++)
		s->frame_info.last_pocs[i] = INT_MIN;

	fm_reset(s->decoder.fm);
	pm_reset(s->decoder.pm);

	return 0;
}

struct dec_ops h264_decoder = {
	.name           = "h264",
	.init           = __h264_decode_init,
	.destory        = __h264_decode_destroy,
	.decode         = __h264_decode_frame,
	.control        = __h264_decode_control,
	.reset          = __h264_decode_reset,
};

struct mpp_decoder* create_h264_decoder()
{
	int i;
	struct h264_dec_ctx *s = (struct h264_dec_ctx*)mpp_alloc(sizeof(struct h264_dec_ctx));
	if(s == NULL)
		return NULL;
	memset(s, 0, sizeof(struct h264_dec_ctx));

	s->decoder.ops = &h264_decoder;
	if(ve_open_device() < 0) {
		mpp_free(s);
		return NULL;
	}
	s->regs_base = ve_get_reg_base();
	logd("ve_reg_base: %lx", s->regs_base);

#ifdef SAVE_REG
	s->fp_reg = fopen("/usr/reg_trace.txt", "wb");
	if(s->fp_reg == NULL) {
		loge("reg_trace.txt open fialed");
	}
#endif

	s->next_output_poc = INT_MIN;
	s->avc_start = 1;
	for(i=0; i<MAX_DELAYED_PIC_COUNT; i++) {
		s->frame_info.last_pocs[i] = INT_MIN;
	}

	s->rotmir_h_offset = 0;
	s->rotmir_v_offset = 0;
	s->rotmir_width = 0;
	s->rotmir_height = 0;

	return &s->decoder;
}
