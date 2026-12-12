/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Some common definition for camera driver.
 *
 * Copyright (C) 2025 ArtInChip Technology Co., Ltd.
 *
 * Authors: Matteo <duanmt@artinchip.com>
 */

#ifndef __CAMERA_DRV_H__
#define __CAMERA_DRV_H__

#include <linux/i2c.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-fwnode.h>
#include <media/v4l2-subdev.h>

#define CAMERA_DEBUG   0

#if CAMERA_DEBUG
#define cam_dbg(f, arg...)	v4l2_dbg(1, debug, sd, f, ##arg)
#else
#define cam_dbg(f, arg...)
#endif
#define cam_info(f, arg...)	v4l2_info(sd, f, ##arg)
#define cam_warn(f, arg...)	v4l2_warn(sd, f, ##arg)
#define cam_err(f, arg...)	v4l2_err(sd, f, ##arg)

#define CAMERA_REG_NULL		0xFFFF

#ifndef MHZ
#define MHZ(x)			((x) * 1000 * 1000)
#endif

struct reg_info {
	u16 reg;
	u16 val;
};

struct reg8_info {
	u8 reg;
	u8 val;
};

struct reg_list {
	u32 num;
	const struct reg_info *regs;
};

struct reg8_list {
	u32 num;
	const struct reg8_info *regs;
};

enum camera_type {
	CAMERA_TYPE_YUV = 0,
	CAMERA_TYPE_RAW = 1,
};

enum camera_power_cmd {
	CAMERA_PWR_OFF = 0,
	CAMERA_PWR_ON = 1,
	CAMERA_PWR_SUSPEND = 2,
	CAMERA_PWR_RESUME = 3,
};

enum camera_io_cmd {
	GET_CURRENT_WIN_CFG,
	SET_FPS,
	SET_FLASH_CTRL,
	GET_SENSOR_EXIF,
	SET_AUTO_FOCUS_WIN,
	SET_AUTO_EXPOSURE_WIN,
	GET_FLASH_FLAG,
	GET_COMBO_SYNC_CODE,
	GET_COMBO_LANE_MAP,
	GET_COMBO_WDR_CFG,
	SET_SENSOR_STANDBY,
};

struct camera_exif_attribute {
	u32 exposure_time_num;
	u32 exposure_time_den;
	u32 fnumber;
	u32 focal_length;
	u32 iso_speed;
	u32 flash_fire;
	u32 brightness;
};

struct camera_exp_gain {
	int exp_val;
	int gain_val;
	int r_gain;
	int b_gain;
};

struct camera_pixfmt {
	u8 *desc;
	u32 code;
	u32 colorspace;
	u32 bpp;	/* Bytes per pixel */
	u32 flags;	/* Reserved for private flag */
};

struct camera_mode {
	u32 id;
	u32 width;
	u32 height;
	struct v4l2_rect ana_crop; /* Analog crop rectangle */
	struct v4l2_rect vis_crop; /* Visible crop: top-left corner from analog crop */
	u32 htot;	/* Total pixels per line: width + fixed hblank */
	u32 vblank;	/* Vertical blanking: frame height = height + vblank */
	u32 pclk;	/* pixel clock rate, in Hz */
	u32 mipi_bps;	/* mipi clock in bps */
	u32 dft_fps;	/* Default FPS */
	u32 flags;	/* Reserved for private flag */

	void *regs;
	u32 reg_num;
	int (*set_size)(struct v4l2_subdev *sd);
};

#define sd_to_camera(sd)	\
	((struct camera_dev *)container_of(sd, struct camera_dev, sd))

void camera_lock(struct v4l2_subdev *sd);
void camera_unlock(struct v4l2_subdev *sd);

struct clk *camera_xclk_get(struct v4l2_subdev *sd);

int camera_read_reg(struct v4l2_subdev *sd, u16 reg, u32 addr_len,
		    u8 *val, u32 data_len);
int camera_write_reg(struct v4l2_subdev *sd, u16 reg, u32 addr_len,
		     u32 val, u32 data_len);
int camera_read_reg_a8_d8(struct v4l2_subdev *sd, u8 reg, u8 *val);
int camera_write_reg_a8_d8(struct v4l2_subdev *sd, u8 reg, u8 val);
int camera_read_reg_a8_d16(struct v4l2_subdev *sd, u8 reg, u16 *val);
int camera_write_reg_a8_d16(struct v4l2_subdev *sd, u8 reg, u16 val);
int camera_read_reg_a16_d8(struct v4l2_subdev *sd, u16 reg, u8 *val);
int camera_write_reg_a16_d8(struct v4l2_subdev *sd, u16 reg, u8 val);
int camera_read_reg_a16_d16(struct v4l2_subdev *sd, u16 reg, u16 *val);
int camera_write_reg_a16_d16(struct v4l2_subdev *sd, u16 reg, u16 val);

const struct camera_mode *camera_find_mode(struct camera_mode *modes, u32 mode_num,
					   int width, int height, bool nearest);
const struct camera_pixfmt *camera_code_to_pixfmt(struct camera_pixfmt *fmts,
						  u32 fmt_num, u32 code);
u32 camera_code_to_bpp(struct camera_pixfmt *fmts, u32 fmt_num, u32 code);
void camera_fill_mbus_format(struct v4l2_mbus_framefmt *fmt,
			     u32 width, u32 height,
			     u32 code, u32 colorspace, u32 field);

int camera_parse_fwnode(struct device *dev, struct v4l2_fwnode_endpoint *ep);
int camera_subdev_init(struct v4l2_subdev *sd, struct i2c_client *client,
		       const struct v4l2_subdev_ops *ops,
		       struct media_pad *pad);
void camera_subdev_deinit(struct v4l2_subdev *sd, struct v4l2_ctrl_handler *ctrl);

#endif /* end of __CAMERA_DRV_H__ */
