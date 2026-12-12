/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <xiaodong.zhao@artinchip.com>
 *  Desc: mpeg4 vars interface
 *
 */

#ifndef _MP4_VARS_H_
#define _MP4_VARS_H_

#include <stdio.h>
#include <stdlib.h>
#include "mp4_decore.h"

#define SIGN(a)        ((a) < 0 ? -1 : 1)
#define _DIV_DIV(a, b) (a > 0) ? (a + (b >> 1)) / b : (a - (b >> 1)) / b

#ifndef MAX
#define MAX(a, b) (((a) > (b)) ? (a) : (b))
#endif

#ifndef MIN
#define MIN(a, b) (((a) < (b)) ? (a) : (b))
#endif

#ifndef CLIP
#define CLIP(a, i, s) (((a) > (s)) ? (s) : MAX(a, i))
#endif

#define Div2Round(x) (((x) >> 1) | ((x) & 1))

#define verify(x) \
    if (!(x))     \
        return 0

/**
 * definitions
 **/
#define VO_START_CODE_MIN  0x100
#define VO_START_CODE_MAX  0x11f

#define VOL_START_CODE     0x12

#define VOS_START_CODE     0x1b0 // visual_object_sequence
#define USR_START_CODE     0x1b2 // user_data
#define GOP_START_CODE     0x1b3 // group of vop
#define VSO_START_CODE     0x1b5 // visual object
#define VOP_START_CODE     0x1b6 // visual object plane
#define STF_START_CODE     0x1c3 // stuffing_start_code
#define SHV_START_CODE     0x020
#define SHV_END_MARKER     0x03f

#define I_VOP              0
#define P_VOP              1
#define B_VOP              2
#define S_VOP              3

#define RECTANGULAR       0
#define BINARY_SHAPE_ONLY 2
#define GRAY_SCALE        3

#define STATIC_SPRITE     1
#define GMC_SPRITE        2

#define RESYNC_MARKER     1

#define NOT_VALID         -2
#define NOT_CODED         -1
#define INTER             0
#define INTER_Q           1
#define INTER4V           2
#define INTRA             3
#define INTRA_Q           4
#define STUFFING          7

// b frames
#define MODB_1        0 // cbpb(default 0) & mb_type not present(default 'derect mode')
#define MODB_00       1 // cbpb and mb_type are all present
#define MODB_01       2 // cbpb not present, mb_type present

#define MB_TYPE_1     0 // direct mode
#define MB_TYPE_01    1 // bi-directional mode
#define MB_TYPE_001   2 // backward mode
#define MB_TYPE_0001  3 // forward mode
#define MB_TYPE_00001 4 // intra mode

#define DIRECT_MODE   MB_TYPE_1
#define BIDIR_MODE    MB_TYPE_01
#define BACKWARD_MODE MB_TYPE_001
#define FORWARD_MODE  MB_TYPE_0001
#define INTRA_MODE    MB_TYPE_00001

extern const char mb_type_name[12][16];

typedef struct {
    int val, len;
} tab_type;

typedef struct {
    int last;
    int run;
    int level;
} event_t;

/*
 * Bit reader state, see mp4_getbits.h for the primitives that work on it.
 * It is a type of its own so the coefficient VLD can keep a copy in locals
 * (mp4_vld_inl.h): decoding a block reads the bitstream and writes the block
 * through the same mp4_stream_t, which would otherwise force a reload of the
 * reader fields after every store.
 */
typedef struct {
    // bit input
    const unsigned char *startptr;
    const unsigned char *rdptr;
    int bitcnt;

    // these ints are supposed to be always aligned, I'm going to use always these two
    // mini-buffers to access to the stream. It's faster! (thanks to Lionel Ulmer)
    unsigned int bit_a, bit_b;
    unsigned int length;
} mp4_bits_t;

typedef struct {
    // block data
    short block[64];

    mp4_bits_t bits;
} mp4_stream_t;

typedef struct _ac_dc {
    /*
     * short, not int: these arrays are the DC/AC prediction state of the whole
     * picture (2.84 MB as int at 1080p, touched once per block, so the walk over
     * them is a memory bound part of the decode).  Everything stored in them is
     * a short already - the block coefficients (ac_store copies a short block),
     * the DC after its CLIP to [-2048,2047], the 1024 default and dc_defval
     * ((1024 + dc_scaler/2)/dc_scaler, 22..130 for dc_scaler in [8,46]) - so
     * halving the width is lossless and halves the bytes moved and the cache
     * lines touched per block.
     */
    short *dc_store_lum; // dc_store_lum[2*rows+1][2*col+1]
    short *ac_left_lum;  // ac_left_lum[2*rows+1][2*col+1][7]
    short *ac_top_lum;   // ac_top_lum[2*rows+1][2*col+1][7]

    short *dc_store_chr[2]; // dc_store_chr[2][rows+1][col+1]
    short *ac_left_chr[2];  // ac_left_chr[2][rows+1][col+1][7]
    short *ac_top_chr[2];   // ac_top_chr[2][rows+1][col+1][7]

    int dc_store_lum_stride;
    int ac_left_lum_stride;
    int ac_top_lum_stride;
    int dc_store_chr_stride;
    int ac_left_chr_stride;
    int ac_top_chr_stride;

    int predict_dir;
    int *pAic_luma_top;
    int *pAic_chroma0_top;
    int *pAic_chroma1_top;
    int Aic_left[4][8];
} ac_dc;

typedef struct {
    int ileft;
    int iabove;
} t_edge;

struct mp4_state;
struct mpeg4_ctx;

typedef struct _mp4_header {
    // data partitioning: one entry per macroblock of the current picture,
    // allocated with hdr.mba_size entries (see mp4_state_alloc())
    uint8_t *a_not_coded;
    int16_t *a_mcbpc; // -1, 0..15 and 255 (stuffing), see get_mcbpc_p_vop()
    int8_t *a_derived_mb_type;
    uint8_t *a_cbpc;
    uint8_t *a_ac_pred_flag;
    int8_t *a_cbpy;
    uint8_t *a_dquant;
    int8_t *a_cbp;
    uint8_t *a_mcsel;
    short (*a_dc_store)[6];
    void *dpart_buf;
    // MPEG-2 quant matrices
    unsigned int intra_quant_matrix[64];
    unsigned int nonintra_quant_matrix[64];
    // vol
    int visual_object_layer_verid;
    int shape;
    int time_increment_resolution;
    int width;
    int height;
    int interlaced;
    int sprite_usage;

    int quant_precision;
    int quant_type; // q_scale_type
    int quarter_pixel;
    int complexity_estimation_disable;
    int resync_marker_disable;
    int data_partitioning;
    int reversible_vlc;
    int scalability;
    int quant_scale;
    // complexity estimation
    int estimation_method;
    int shape_complexity_estimation_disable;
    int opaque;
    int transparent;
    int intra_cae;
    int inter_cae;
    int no_update;
    int upsampling;
    int texture_complexity_estimation_set_1_disable;
    int intra_blocks;
    int inter_blocks;
    int inter4v_blocks;
    int not_coded_blocks;
    int texture_complexity_estimation_set_2_disable;
    int dct_coefs;
    int dct_lines;
    int vlc_symbols;
    int vlc_bits;
    int motion_compensation_complexity_disable;
    int apm;
    int npm;
    int interpolate_mc_q;
    int forw_back_mc_q;
    int halfpel2;
    int halfpel4;
    int version2_complexity_estimation_disable;
    int sadct;
    int quarterpel;
    int newpred_enable;

    // svh
    int short_video_header;
    int temporal_reference;
    int picture_coding_type;

    // gob
    int gob_number;

    // gop
    int gob_header_emtpy;
    int time_code;

    // vop
    int old_prediction_type;
    int last_coded_prediction_type;
    int prediction_type;
    int old_time_base;
    int time_base;
    unsigned long ts_picnum;    /* picture this VOP header was parsed for */

    int time_inc;
    int vop_coded;
    int rounding_type;
    int constant_alpha;
    int intra_dc_vlc_thr;
    int use_intra_dc_vlc;
    int quantizer;
    int fcode_for;
    int fcode_back;
    int shape_coding_type;
    int trb; // temporal diff. between next and previous reference VOP
    int trd; // temporal diff. between current B-VOP and previous reference VOP
    int trbi;
    int trdi;
    int display_time_next;
    int display_time_prev;
    int tframe; // see paragraph 7.7.2.2

    // video packet
    int macroblock_number;
    int header_extension_code;

    int mb_intra;
    int mb_fwd_mc;
    int mb_bwd_mc;
    // macroblock
    int not_coded;
    int mcbpc;
    int derived_mb_type;
    int cbpc;
    int ac_pred_flag;
    int cbpy;
    int dquant;
    int cbp;
    //
    int modb;
    int mb_type;
    int cbpb;
    int dbquant;
    //
    int mcsel; // use GMC if mcsel = 1, or use local mv

    // extra/derived
    int mba_size;
    int mb_xsize;
    int mb_ysize;
    int packetnum; // if ~0 indicates the presece of at least 1 video packet
    int mba;
    int mb_xpos;
    int mb_ypos;
    int dc_scaler;
    int num_mb_in_gob;   // shv
    int num_gobs_in_vop; // shv

    int mb_in_vop_length;
    int resync_length;
    int intrablock_rescaled; // indicates, when the quantizer changes inside a VOP, that

    int iEffectiveWarpingPoints;
    int no_of_sprite_warping_points;
    int warping_points[4][2];
    int sprite_warping_accuracy;
    int sprite_brightness_change;

    // interlace
    int top_field_first;
    int alternate_vertical_scan_flag;
    int dct_type;
    int field_prediction;
    int forward_top_field_reference;
    int forward_bottom_field_reference;
    int backward_top_field_reference;
    int backward_bottom_field_reference;

    int h263_aic;
    int h263_aic_dir;
    int slice_structured;
    int modified_qantization;
    t_edge gob_edge;

} mp4_header;




typedef struct {
    int X0, Y0;
    int XX, YX, XY, YY;
    int rounder1, rounder2;
    int64_t shifter;
} affine_transform_t;

struct _reference;

typedef event_t(vld_proc)(mp4_stream_t *ld);
typedef vld_proc *vld_proc_ptr;

typedef struct {
    int x, y;
} motion_vector_t;

typedef struct mp4_state {
    /* owning decoder: every per-stream buffer lives in it, so nothing here may
     * be shared between decoder instances */
    struct mpeg4_ctx *ctx;
    unsigned long mpeg_coef_matrix[6][64];
    /* one bit per block position that can be non zero: exact for inter blocks,
     * a superset for intra ones (MP4_NZ_INTRA_MASK).  The emitters walk the set
     * bits instead of scanning all 64 positions. */
    unsigned long long nz_mask[6];
    /* coefficients of each block, counted by the same pass that builds nz_mask;
     * the emitters pick the cheaper walk -- mask or 64 entry scan -- with it */
    unsigned char nz_count[6];
    /* set once the macroblock's mb_cfg slot and descriptors are in place, after
     * which the blocks append their coefficient words themselves (inter ones in
     * the vld loop, intra ones through mpeg_emit_mb_coeff) and mpeg_coef_matrix
     * is skipped.  B/S vop and data partitioning never set it. */
    int mb_cfg_early;
    int mp4_direct_mv[8][2]; // storing direct motion vectors
    int mp4_mv_data[2];
    int mp4_mv_res[2];

    long gmc_lum_mv_x;
    long gmc_lum_mv_y;
    long gmc_chrom_mv_x;
    long gmc_chrom_mv_y;

    mp4_header hdr;

    /* signed char, not int: the values are the macroblock types (INTER..STUFFING
     * = 0..7) and the two flags NOT_CODED (-1) / NOT_VALID (-2), so a byte holds
     * them all.  These are walked once per macroblock and were 70 KB each as
     * int, which is three more streams for the prefetcher to track. */
    /* [mb_height+1][mb_width+2] and friends, sized at allocation */
    signed char *modemap;      // modemap[mb_height+1][mb_width+2]
    signed char *codedmap;     // codedmap[mb_height][mb_width]
    char *quant_store;         // quant_store[mb_height+1][mb_width+1]
    motion_vector_t (*mv)[6];     // mv[mb_height+1][mb_width+2][6][2]
    motion_vector_t (*mv_back)[6]; // mv_back[mb_height+1][mb_width+2][6][2]

    signed char *fieldpredictedmap;	/* 0 / 1, see the comment on modemap */
    int fieldpredictedmap_stride;
    char *fieldrefmap;
    int fieldrefmap_stride;

    motion_vector_t (*mv_field)[6];

    int modemap_stride;
    int codedmap_stride;
    int quant_store_stride;
    int MV_stride;

    // b-vop
    motion_vector_t mv_pfor[2]; // top and bottom field
    motion_vector_t mv_pback[2];
    int prefixed;                     // avoid delay caused by B-VOPs using prefixed information, no_delay_frame_flag is on
    int history_prefixed;             // there was a prefixed I-VOP, b_vop_grouping is on
    int preceding_vop_coding_type;

    ac_dc coeff_pred;

    /* cached reciprocal of hdr.dc_scaler for the intra DC prediction */
    int dc_scaler_cache;
    unsigned int dc_recip;

    int horizontal_size;
    int vertical_size;
    int mb_width;
    int mb_height;

    unsigned long frame_ctr; // picture counter, used to detect re-parsed VOP headers

    // user data info
    int packet_format;
    int userdata_codec_version;
    int userdata_build_number;
    int *data_offset;
    short packet_num;

    int bad_header; /* Contains error returned when parsing last received VOL header */

    void (*set_gmc_mv)(struct mp4_state *);
    vld_proc_ptr vld_inter_fun;
    vld_proc_ptr vld_intra_fun;
    int vld_inline;			/* use mp4_vld_inl.h for the plain variants */

    int test_timeinc;

    affine_transform_t at_lum;
    affine_transform_t at_chrom;


    // data partitioning extra stuff
    int error_flag; // signal if the previous video packet was errouneous
} mp4_state_t;

typedef struct mb_config_info {
    uint32_t *ptr;  // the mb info data ptr in mpeg12->mb_cfg_addr
    int len;        // the mb info length (including header)
} mb_config_info_t;

/* One VE job: the worker configures and kicks it, then waits for the IRQ and
 * releases the client. */
typedef struct mp4_ve_job {
    int active;                 // kicked, not reaped yet
    int deferred;               // reaped by the next picture instead of inline
    int kicked_now;             // the picture being processed right now kicked it
    int type;                   // picture type, for the timing book
    int table_len;              // used prefix handed to the engine
    int done;                   // IRQ taken and hardware released by the worker
    int submit_failed;          // parsed but not submitted: do not display
    unsigned int status;        // VE status of this job

    // marks of this job, closed a picture later (MPEG_TS_JOB_STASH)
    unsigned long long t_pic, t_parse, t_parse_done;
    unsigned long long t_slice, t_save, t_submit;

    // deferred render commit
    int commit;                 // the render decision below has to be executed
    int prediction_type;
    int cur_frame_id;
    int cur_rotmir_id;
    int eos;
} mp4_ve_job_t;

/* ping-pong macroblock table buffers: the parser fills one while the engine
 * reads the other (VE overlap) */
#define MPEG4_MB_CFG_BUFS       (2)

/* worst-case words one macroblock appends; the per-slot reservation guard */
#define MPEG4_MB_INFO_WORDS     (384 + 64)

/* the engine addresses at most 5 frames as references */
#define MPEG4_MAX_FRAME_NUM     (5)
/* last, next and the picture being decoded */
#define MPEG4_REF_NUM           (3)
/* display frames on top of the reference ones */
#define MPEG4_EXTRA_FRAME_MAX   (MPEG4_MAX_FRAME_NUM - MPEG4_REF_NUM)
/* rotation output buffers, on top of the display frames */
#define MPEG4_ROT_FRAME_NUM     (2)
/* ref->frame[]: reference frames first, then ref_frame_num + rotated frame id,
 * see ensure_frame_manager_created() */
#define MPEG4_FRAME_NUM         (MPEG4_REF_NUM + MPEG4_ROT_FRAME_NUM + \
                                 MPEG4_EXTRA_FRAME_MAX)
typedef struct _reference {
    struct mpeg4_ctx *ctx;  // owning decoder, see struct mp4_state
    int decoder_allocated;  // dimension dependent buffers are in place

    struct frame *frame[MPEG4_FRAME_NUM];
    /* frame is waiting for the renderer, and whether it is to be shown */
    unsigned char frame_pending[MPEG4_FRAME_NUM];
    unsigned char frame_render[MPEG4_FRAME_NUM];
    int frame_pair[MPEG4_FRAME_NUM];  // on a rotated frame: its un-rotated source
    int fwd_frame_id;     // mp4_forw_buf_id
    int bwd_frame_id;     // mp4_back_buf_id
    int cur_frame_id;     // mp4_recon_buf_id
    int cur_rotmir_id;
    int need_get_frame;
    int pending_submit;   // VOP parsed, its frame/submit waits for the next call
    int pending_deferred; // deferred decision kept across that retry
    int find_top_field;
    int find_bot_field;

    int h_offset;
    int v_offset;
    int rotmir_h_stride;
    int rotmir_v_stride;
    int rotmir_h_real_size;
    int rotmir_v_real_size;

    // Chroma mv, fwd_mv_c[top/bottom][x/y]
    int fwd_mv_c[2][2];
    int bwd_mv_c[2][2];

    // Ping-pong macroblock tables: the parser fills one while the in-flight
    // job reads the other.  Sized for the measured envelope; a per-slot
    // reservation catches an overflow instead of running past the buffer.
    int mb_cfg_info_list_len;
    mb_config_info_t *mb_cfg_info_list; // all of the mb_infos in this picture
    struct ve_buffer *mb_cfg_buf[MPEG4_MB_CFG_BUFS];
    int mb_cfg_capacity;        // bytes per buffer
    int mb_cfg_parse_idx;       // buffer the parser writes
    int mb_cfg_job_idx;         // buffer the in-flight job reads
    int mb_cfg_overflow;        // this picture no longer fits
    unsigned int mb_cfg_max_used;   // peak used prefix, for sizing
    /* Overflow sink, one per instance: the picture it belongs to is dropped */
    uint32_t mb_cfg_scratch[MPEG4_MB_INFO_WORDS];
    struct ve_buffer *mb_cfg_phy_addr;  // active buffer, == mb_cfg_buf[parse]
    uint32_t *mb_cfg_data;              // its mapping
    uint32_t *cur_mb_cfg_ptr;

    int ve_pipeline;            // 0 disables the overlap
    mp4_ve_job_t ve_job;

    struct mp4_state *mp4_state;
    mp4_stream_t *ld;

} reference_t;

/**
 * prototypes of main decore functions
 */
int decore_frame(reference_t *ref, unsigned char *stream, int length);
int mp4_job_deferred(const struct mp4_state *mp4_state);
void mb_cfg_begin_picture(reference_t *ref);

/*
 * MPEG4_VE_TRACE=1 prints the picture phases, to see where a stream stalls on
 * the board.  Off, this compiles to nothing but a cached flag test.
 */
int mp4_ve_trace_on(void);
#define MP4_VE_TRACE(...)	do { \
					if (mp4_ve_trace_on()) \
						printf("[mpeg4] " __VA_ARGS__); \
				} while (0)

int decore_alloc(reference_t *ref);
int decore_dealloc(reference_t *ref);
int decore_release(reference_t *ref);
int get_mp4_picture(reference_t *ref);
void submit_mp4_picture(reference_t *ref, int deferred);

#endif // _MP4_VARS_H_
