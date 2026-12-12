// SPDX-License-Identifier: GPL-2.0-only
/*
 * Sony IMX307 Camera Sensor Driver
 *
 * Copyright (C) 2020-2025 ArtInChip Technology Co., Ltd.
 *
 * Authors:  Matteo <duanmt@artinchip.com>
 *
 */
#include <asm/unaligned.h>

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/pm_runtime.h>

#include <media/v4l2-ctrls.h>
#include <media/v4l2-fwnode.h>
#include <media/v4l2-subdev.h>
#include <media/v4l2-image-sizes.h>

#include "camera.h"

/* Streaming Mode */
#define IMX_REG_MODE_SELECT	0x3000
#define IMX_MODE_STANDBY	0x01
#define IMX_MODE_STREAMING	0x00

/* Group hold register */
#define IMX_REG_HOLD		0x3001

/* Lines per frame */
#define IMX_REG_LPFR		0x3018

/* Chip ID */
#define IMX_REG_ID		0x3441
#define IMX307_ID		0x0C0C

/* Exposure control */
#define IMX_REG_SHUTTER		0x3020
#define IMX_EXPOSURE_MIN	1
#define IMX_EXPOSURE_MAX	0xFFFF
#define IMX_EXPOSURE_OFFSET	9
#define IMX_EXPOSURE_STEP	1
#define IMX_EXPOSURE_DEFAULT	0x0465

/* Analog gain control */
#define IMX_REG_AGAIN		0x3014
#define IMX_AGAIN_MIN		0
#define IMX_AGAIN_MAX		230
#define IMX_AGAIN_STEP		1
#define IMX_AGAIN_DEFAULT	0

/* Input clock rate */
#define IMX_INCLK_RATE		24000000

/* CSI2 HW configuration */
#define IMX_LINK_FREQ		594000000
#define IMX_NUM_DATA_LANES	4

#define IMX307_MODE_HD720P	0
#define IMX307_MODE_HD1080P	1
#define IMX307_MODE_DEFAULT	IMX307_MODE_HD720P

/**
 * sct imx_mode - IMX sensor mode structure
 * @width: Frame width
 * @height: Frame height
 * @code: Format code
 * @hblank: Horizontal blanking in lines
 * @vblank: Vertical blanking in lines
 * @vblank_min: Minimum vertical blanking in lines
 * @vblank_max: Maximum vertical blanking in lines
 * @pclk: Sensor pixel clock
 * @link_freq_idx: Link frequency index
 * @reg_list: Register list for sensor mode
 */
struct imx_mode {
	u32 width;
	u32 height;
	u32 code;
	u32 hblank;
	u32 hmargin;
	u32 vblank;
	u32 vblank_min;
	u32 vblank_max;
	u32 vmargin;
	u64 pclk;
	u32 link_freq_idx;
	struct reg_list reg_list;
};

/**
 * struct imx_dev - IMX sensor device structure
 * @dev: Pointer to generic device
 * @client: Pointer to i2c client
 * @sd: V4L2 sub-device
 * @pad: Media pad. Only one pad supported
 * @reset_gpio: Sensor reset gpio
 * @inclk: Sensor input clock
 * @ctrl_handler: V4L2 control handler
 * @link_freq_ctrl: Pointer to link frequency control
 * @pclk_ctrl: Pointer to pixel clock control
 * @hblank_ctrl: Pointer to horizontal blanking control
 * @vblank_ctrl: Pointer to vertical blanking control
 * @exp_ctrl: Pointer to exposure control
 * @again_ctrl: Pointer to analog gain control
 * @vblank: Vertical blanking in lines
 * @cur_mode: Pointer to current selected sensor mode
 * @mutex: Mutex for serializing sensor controls
 * @streaming: Flag indicating streaming state
 */
struct imx_dev {
	struct device *dev;
	struct i2c_client *client;
	struct gpio_desc *reset_gpio;
	struct clk *inclk;

	struct v4l2_subdev sd;
	struct media_pad pad;
	struct v4l2_fwnode_endpoint ep;

	struct v4l2_ctrl_handler ctrl_handler;
	struct v4l2_ctrl *link_freq_ctrl;
	struct v4l2_ctrl *pclk_ctrl;
	struct v4l2_ctrl *hblank_ctrl;
	struct v4l2_ctrl *vblank_ctrl;
	struct {
		struct v4l2_ctrl *exp_ctrl;
		struct v4l2_ctrl *again_ctrl;
	};

	u32 vblank;
	const struct imx_mode *cur_mode;
	struct mutex mutex;
	bool streaming;
};

static const s64 link_freq[] = {
	IMX_LINK_FREQ,
};

static const struct reg_info mode_720p30_4lane_10bit_regs[] = {
	//sensor stanby
	{0x3000, 0x01},
	{0x3001, 0x01},
	{0x3002, 0x01},
	//setting
	{0x3005, 0x00},
	{0x3007, 0x10}, //720P:0X10
	{0x3009, 0x02}, //30fps:0x02/60fps:0x01
	{0x3018, 0xEE},
	{0x3019, 0x02},
	{0x301A, 0x00},
	{0x301C, 0xC8},
	{0x301D, 0x19},
	{0x3044, 0x00},
	{0x305C, 0x20}, //0x10:INCKSEL1 74.25MHz/0x20:INCKSEL1 37.125MHz
	{0x305D, 0x00}, //0x00:INCKSEL2 74.25MHz/0x00:INCKSEL2 37.125MHz
	{0x305E, 0x20}, //0x10:INCKSEL3 74.25MHz/0x20:INCKSEL3 37.125MHz
	{0x305F, 0x01}, //0x01:INCKSEL4 74.25MHz/0x01:INCKSEL4 37.125MHz

	{0x3129, 0x1D},
	{0x315E, 0x1A},
	{0x3164, 0x1A},
	{0x317C, 0x12},
	{0x31EC, 0x37},

	//These registers are set in CS1A2 interface only
	{0x3405, 0x20}, //2Lane_30:0x10/2Lane_60:0x00/4Lane_30:0x20/4Lane_60:0x10
	{0x3407, 0x03}, //0x01:2Lane/0x03:4Lane (physical lane number)
	{0x3414, 0x04},
	{0x3418, 0xD9},
	{0x3419, 0x02},
	{0x3441, 0x0A}, //0x0A0A:RAW10/0x0C0C:RAW12 (0x3442、0x3441)
	{0x3442, 0x0A}, //0x0A0A:RAW10/0x0C0C:RAW12 (0x3442、0x3441)
	{0x3443, 0x03}, //0x01:2Lane/0x03:4Lane
	{0x3444, 0x20}, //0x2520:INCK=37.125MHz/0x4A40:INCK=74.25MHz (0x3445、0x3444)
	{0x3445, 0x25}, //0x2520:INCK=37.125MHz/0x4A40:INCK=74.25MHz (0x3445、0x3444)
	{0x3446, 0x47}, //720P 2Lane_30:0x4F/2Lane_60:0x67/4Lane_30:0x47/4Lane_60:0x4F
	{0x3447, 0x00},
	{0x3448, 0x17}, //720P 2Lane_30:0x2F/2Lane_60:0x57/4Lane_30:0x17/4Lane_60:0x2F
	{0x3449, 0x00},
	{0x344A, 0x0F}, //720P 2Lane_30:0x17/2Lane_60:0x2F/4Lane_30:0x0F/4Lane_60:0x17
	{0x344B, 0x00},
	{0x344C, 0x0F}, //720P 2Lane_30:0x17/2Lane_60:0x27/4Lane_30:0x0F/4Lane_60:0x17
	{0x344D, 0x00},
	{0x344E, 0x0F}, //720P 2Lane_30:0x17/2Lane_60:0x2F/4Lane_30:0x0F/4Lane_60:0x17
	{0x344F, 0x00},
	{0x3450, 0x2B}, //720P 2Lane_30:0x57/2Lane_60:0xBF/4Lane_30:0x2B/4Lane_60:0x57
	{0x3451, 0x00},
	{0x3452, 0x0B}, //720P 2Lane_30:0x17/2Lane_60:0x2F/4Lane_30:0x0B/4Lane_60:0x17
	{0x3453, 0x00},
	{0x3454, 0x0F}, //720P 2Lane_30:0x17/2Lane_60:0x27/4Lane_30:0x0F/4Lane_60:0x17
	{0x3455, 0x00},
	{0x3472, 0x1C},
	{0x3473, 0x05},
	{0x3480, 0x49}, //INCK=37.125MHz:0x49/INCK=74.25MHz:0x92 (according to INCK)
	//stanby cancel
	{0x3000, 0x00},
	{0x3001, 0x00},
	{0x3002, 0x00},
};

/* Sensor mode registers, input MCLK: 37.125 MHz */
static const struct reg_info mode_1080p30_2lane_10bit_regs[] = {
	//sensor stanby
	{0x3000, 0x01},
	{0x3001, 0x01},
	{0x3002, 0x01},
	//setting
	{0x3005, 0x00},
	{0x3007, 0x00},
	{0x3009, 0x02},
	{0x300A, 0x3C},
	{0x300B, 0x00},
	{0x3011, 0x0A},
	{0x3014, 0x00},
	{0x3018, 0x65},
	{0x3019, 0x04},
	{0x301A, 0x0},
	{0x301C, 0x30},
	{0x301D, 0x11},
	{0x3022, 0x00},
	{0x3046, 0x00},
	{0x3048, 0x00},
	{0x3049, 0x08},
	{0x304B, 0x0A},
	{0x305C, 0x18},
	{0x305D, 0x03},
	{0x305E, 0x20},
	{0x305F, 0x01},
	{0x309E, 0x4A},
	{0x309F, 0x4A},

	{0x311C, 0x0E},
	{0x3128, 0x04},
	{0x3129, 0x1D},
	{0x313B, 0x41},
	{0x315E, 0x1A},
	{0x3164, 0x1A},
	{0x317C, 0x12},
	{0x31EC, 0x37},

	{0x3405, 0x10},
	{0x3407, 0x01},
	{0x3414, 0x0A},
	{0x3418, 0x49},
	{0x3419, 0x04},
	{0x3441, 0x0A},
	{0x3442, 0x0A},
	{0x3443, 0x01},
	{0x3444, 0x20},
	{0x3445, 0x25},
	{0x3446, 0x57},
	{0x3447, 0x00},
	{0x3448, 0x37},
	{0x3449, 0x00},
	{0x344A, 0x1F},
	{0x344B, 0x00},
	{0x344C, 0x1F},
	{0x344D, 0x00},
	{0x344E, 0x1F},
	{0x344F, 0x00},
	{0x3450, 0x77},
	{0x3451, 0x00},
	{0x3452, 0x1F},
	{0x3453, 0x00},
	{0x3454, 0x17},
	{0x3455, 0x00},
	{0x3472, 0x9C},
	{0x3473, 0x07},
	{0x3480, 0x49},
	// stanby cancel
	{0x3000, 0x00},
	{0x3001, 0x00},
	{0x3002, 0x00},
};

/* Supported sensor mode configurations */
static const struct imx_mode supported_mode[] = {
	{
		.width = HD_720_WIDTH,
		.height = HD_720_HEIGHT,
		.hblank = 0x19c8,
		.hmargin = 4 + 8 + 9 + 4 + 3,
		.vblank = 0x2ee,
		.vblank_min = 0,
		.vblank_max = 0xFFFF,
		.vmargin = 5 + 4,
		.pclk = 60000000,
		.link_freq_idx = 0,
		.code = MEDIA_BUS_FMT_Y10_1X10,
		.reg_list = {
			.num = ARRAY_SIZE(mode_720p30_4lane_10bit_regs),
			.regs = mode_720p30_4lane_10bit_regs,
		},
	},
	{
		.width = HD_1080_WIDTH,
		.height = HD_1080_HEIGHT,
		.hblank = 342,
		.hmargin = 4 + 8 + 9 + 4 + 3,
		.vblank = 2560,
		.vblank_min = 0,
		.vblank_max = 0xFFFF,
		.vmargin = 9 + 8,
		.pclk = 396000000,
		.link_freq_idx = 0,
		.code = MEDIA_BUS_FMT_SGBRG10_1X10,
		.reg_list = {
			.num = ARRAY_SIZE(mode_1080p30_2lane_10bit_regs),
			.regs = mode_1080p30_2lane_10bit_regs,
		},
	}
};
#define IMX_MODE_NUM	(ARRAY_SIZE(supported_mode))

/**
 * sd_to_imx() - IMX V4L2 sub-device to IMX device.
 * @subdev: pointer to IMX V4L2 sub-device
 *
 * Return: pointer to IMX device
 */
static inline struct imx_dev *sd_to_imx(struct v4l2_subdev *subdev)
{
	return container_of(subdev, struct imx_dev, sd);
}

static int imx_read_reg(struct imx_dev *imx, u16 reg, u32 len, u16 *val)
{
	return camera_read_reg(&imx->sd, reg, 2, (u8 *)val, len);
}

static int imx_write_reg(struct imx_dev *imx, u16 reg, u32 len, u16 val)
{
	return camera_write_reg(&imx->sd, reg, 2, val, len);
}

/**
 * imx_write_regs() - Write a list of registers
 * @imx: pointer to IMX device
 * @regs: list of registers to be written
 * @num: length of registers array
 *
 * Return: 0 if successful. error code otherwise.
 */
static int imx_write_regs(struct imx_dev *imx,
			  const struct reg_info *regs, u32 num)
{
	unsigned int i;
	int ret;

	for (i = 0; i < num; i++) {
		ret = imx_write_reg(imx, regs[i].reg, 1, regs[i].val);
		if (ret)
			return ret;
	}

	return 0;
}

/**
 * imx_update_controls() - Update control ranges based on streaming mode
 * @imx: pointer to IMX device
 * @mode: pointer to imx_mode sensor mode
 *
 * Return: 0 if successful, error code otherwise.
 */
static int imx_update_controls(struct imx_dev *imx,
			       const struct imx_mode *mode)
{
	int ret;

	ret = __v4l2_ctrl_s_ctrl(imx->link_freq_ctrl, mode->link_freq_idx);
	if (ret)
		return ret;

	ret = __v4l2_ctrl_s_ctrl(imx->hblank_ctrl, mode->hblank);
	if (ret)
		return ret;

	return __v4l2_ctrl_modify_range(imx->vblank_ctrl, mode->vblank_min,
					mode->vblank_max, 1, mode->vblank);
}

/**
 * imx_update_exp_gain() - Set updated exposure and gain
 * @imx: pointer to IMX device
 * @exposure: updated exposure value
 * @gain: updated analog gain value
 *
 * Return: 0 if successful, error code otherwise.
 */
static int imx_update_exp_gain(struct imx_dev *imx, u32 exposure, u32 gain)
{
	u32 lpfr, shutter;
	int ret;

	lpfr = imx->vblank + imx->cur_mode->height;
	shutter = lpfr - exposure;

	dev_dbg(imx->dev, "Set exp %u, analog gain %u, shutter %u, lpfr %u",
		exposure, gain, shutter, lpfr);

	ret = imx_write_reg(imx, IMX_REG_HOLD, 1, 1);
	if (ret)
		return ret;

	ret = imx_write_reg(imx, IMX_REG_LPFR, 3, lpfr);
	if (ret)
		goto error_release_group_hold;

	ret = imx_write_reg(imx, IMX_REG_SHUTTER, 3, shutter);
	if (ret)
		goto error_release_group_hold;

	ret = imx_write_reg(imx, IMX_REG_AGAIN, 2, gain);

error_release_group_hold:
	imx_write_reg(imx, IMX_REG_HOLD, 1, 0);

	return ret;
}

/**
 * imx_set_ctrl() - Set subdevice control
 * @ctrl: pointer to v4l2_ctrl structure
 *
 * Supported controls:
 * - cluster controls:
 *   - V4L2_CID_EXPOSURE
 *
 * Return: 0 if successful, error code otherwise.
 */
static int imx_set_ctrl(struct v4l2_ctrl *ctrl)
{
	struct imx_dev *imx =
		container_of(ctrl->handler, struct imx_dev, ctrl_handler);
	u32 analog_gain;
	u32 exposure;
	int ret;

	switch (ctrl->id) {
	case V4L2_CID_EXPOSURE:
		/* Set controls only if sensor is in power on state */
		if (!pm_runtime_get_if_in_use(imx->dev))
			return 0;

		exposure = ctrl->val;
		analog_gain = imx->again_ctrl->val;

		dev_dbg(imx->dev, "Received exp %u, analog gain %u",
			exposure, analog_gain);

		ret = imx_update_exp_gain(imx, exposure, analog_gain);

		pm_runtime_put(imx->dev);

		break;
	default:
		dev_err(imx->dev, "Invalid control %d", ctrl->id);
		ret = -EINVAL;
	}

	return ret;
}

/* V4l2 subdevice control ops*/
static const struct v4l2_ctrl_ops imx_ctrl_ops = {
	.s_ctrl = imx_set_ctrl,
};

/**
 * imx_enum_mbus_code() - Enumerate V4L2 sub-device mbus codes
 * @sd: pointer to IMX V4L2 sub-device structure
 * @sd_state: V4L2 sub-device configuration
 * @code: V4L2 sub-device code enumeration need to be filled
 *
 * Return: 0 if successful, error code otherwise.
 */
static int imx_enum_mbus_code(struct v4l2_subdev *sd,
			      struct v4l2_subdev_state *sd_state,
			      struct v4l2_subdev_mbus_code_enum *code)
{
	if (code->index >= IMX_MODE_NUM)
		return -EINVAL;

	code->code = supported_mode[code->index].code;
	return 0;
}

/**
 * imx_enum_frame_size() - Enumerate V4L2 sub-device frame sizes
 * @sd: pointer to IMX V4L2 sub-device structure
 * @sd_state: V4L2 sub-device configuration
 * @fsize: V4L2 sub-device size enumeration need to be filled
 *
 * Return: 0 if successful, error code otherwise.
 */
static int imx_enum_frame_size(struct v4l2_subdev *sd,
			       struct v4l2_subdev_state *sd_state,
			       struct v4l2_subdev_frame_size_enum *fsize)
{
	if (fsize->index >= IMX_MODE_NUM)
		return -EINVAL;

	if (fsize->code != supported_mode[fsize->index].code)
		return -EINVAL;

	fsize->min_width = supported_mode[fsize->index].width;
	fsize->max_width = fsize->min_width;
	fsize->min_height = supported_mode[fsize->index].height;
	fsize->max_height = fsize->min_height;
	return 0;
}

/**
 * imx_fill_pad_format() - Fill subdevice pad format
 *                            from selected sensor mode
 * @imx: pointer to IMX device
 * @mode: pointer to imx_mode sensor mode
 * @fmt: V4L2 sub-device format need to be filled
 */
static void imx_fill_pad_format(struct imx_dev *imx,
				const struct imx_mode *mode,
				struct v4l2_subdev_format *fmt)
{
	fmt->format.width = mode->width;
	fmt->format.height = mode->height;
	fmt->format.code = mode->code;
	fmt->format.field = V4L2_FIELD_NONE;
	fmt->format.colorspace = V4L2_COLORSPACE_RAW;
	fmt->format.ycbcr_enc = V4L2_YCBCR_ENC_DEFAULT;
	fmt->format.quantization = V4L2_QUANTIZATION_DEFAULT;
	fmt->format.xfer_func = V4L2_XFER_FUNC_NONE;
}

/**
 * imx_get_pad_format() - Get subdevice pad format
 * @sd: pointer to IMX V4L2 sub-device structure
 * @sd_state: V4L2 sub-device configuration
 * @fmt: V4L2 sub-device format, need to be output
 *
 * Return: 0 if successful, error code otherwise.
 */
static int imx_get_pad_format(struct v4l2_subdev *sd,
			      struct v4l2_subdev_state *sd_state,
			      struct v4l2_subdev_format *fmt)
{
	struct imx_dev *imx = sd_to_imx(sd);

	mutex_lock(&imx->mutex);

	if (fmt->which == V4L2_SUBDEV_FORMAT_TRY) {
		struct v4l2_mbus_framefmt *framefmt;

		framefmt = v4l2_subdev_get_try_format(sd, sd_state, fmt->pad);
		fmt->format = *framefmt;
	} else {
		imx_fill_pad_format(imx, imx->cur_mode, fmt);
	}

	mutex_unlock(&imx->mutex);

	return 0;
}

static const struct imx_mode *imx_code_to_mode(u32 code)
{
	int i;

	for (i = 0; i < IMX_MODE_NUM; i++)
		if (supported_mode[i].code == code)
			return &supported_mode[i];

	return &supported_mode[IMX307_MODE_DEFAULT];
}

/**
 * imx_set_pad_format() - Set subdevice pad format
 * @sd: pointer to IMX V4L2 sub-device structure
 * @sd_state: V4L2 sub-device configuration
 * @fmt: V4L2 sub-device format need to be set
 *
 * Return: 0 if successful, error code otherwise.
 */
static int imx_set_pad_format(struct v4l2_subdev *sd,
			      struct v4l2_subdev_state *sd_state,
			      struct v4l2_subdev_format *fmt)
{
	struct v4l2_mbus_framefmt *mbus_fmt = &fmt->format;
	struct imx_dev *imx = sd_to_imx(sd);
	const struct imx_mode *mode = NULL;
	int ret = 0;

	mutex_lock(&imx->mutex);
	if (imx->streaming) {
		ret = -EBUSY;
		goto out;
	}

	if (fmt->which == V4L2_SUBDEV_FORMAT_TRY) {
		struct v4l2_mbus_framefmt *framefmt;

		framefmt = v4l2_subdev_get_try_format(sd, sd_state, fmt->pad);
		*framefmt = fmt->format;
	} else {
		if (mbus_fmt->code == imx->cur_mode->code)
			goto out;

		mode = imx_code_to_mode(mbus_fmt->code);
		ret = imx_update_controls(imx, mode);
		if (!ret)
			imx->cur_mode = mode;
	}

out:
	mutex_unlock(&imx->mutex);

	return ret;
}

/**
 * imx_init_pad_cfg() - Initialize sub-device pad configuration
 * @sd: pointer to IMX V4L2 sub-device structure
 * @sd_state: V4L2 sub-device configuration
 *
 * Return: 0 if successful, error code otherwise.
 */
static int imx_init_pad_cfg(struct v4l2_subdev *sd,
			    struct v4l2_subdev_state *sd_state)
{
	struct imx_dev *imx = sd_to_imx(sd);
	struct v4l2_subdev_format fmt = { 0 };

	fmt.which = sd_state ? V4L2_SUBDEV_FORMAT_TRY : V4L2_SUBDEV_FORMAT_ACTIVE;
	imx_fill_pad_format(imx, &supported_mode[IMX307_MODE_DEFAULT], &fmt);

	return imx_set_pad_format(sd, sd_state, &fmt);
}

/**
 * imx_start_streaming() - Start sensor stream
 * @imx: pointer to IMX device
 *
 * Return: 0 if successful, error code otherwise.
 */
static int imx_start_streaming(struct imx_dev *imx)
{
	const struct reg_list *reg_list;
	int ret;

	/* Write sensor mode registers */
	reg_list = &imx->cur_mode->reg_list;
	ret = imx_write_regs(imx, reg_list->regs, reg_list->num);
	if (ret) {
		dev_err(imx->dev, "fail to write initial registers");
		return ret;
	}

	/* Initial regulator stabilization period */
	usleep_range(18000, 20000);

	return 0;
}

/**
 * imx_stop_streaming() - Stop sensor stream
 * @imx: pointer to IMX device
 *
 * Return: 0 if successful, error code otherwise.
 */
static int imx_stop_streaming(struct imx_dev *imx)
{
	return imx_write_reg(imx, IMX_REG_MODE_SELECT, 1, IMX_MODE_STANDBY);
}

/**
 * imx_set_stream() - Enable sensor streaming
 * @sd: pointer to IMX subdevice
 * @enable: set to enable sensor streaming
 *
 * Return: 0 if successful, error code otherwise.
 */
static int imx_set_stream(struct v4l2_subdev *sd, int enable)
{
	struct imx_dev *imx = sd_to_imx(sd);
	int ret;

	mutex_lock(&imx->mutex);

	if (imx->streaming == enable) {
		mutex_unlock(&imx->mutex);
		return 0;
	}

	if (enable) {
		ret = pm_runtime_resume_and_get(imx->dev);
		if (ret)
			goto error_unlock;

		ret = imx_start_streaming(imx);
		if (ret)
			goto error_power_off;
	} else {
		imx_stop_streaming(imx);
		pm_runtime_put(imx->dev);
	}

	imx->streaming = enable;

	mutex_unlock(&imx->mutex);

	return 0;

error_power_off:
	pm_runtime_put(imx->dev);
error_unlock:
	mutex_unlock(&imx->mutex);

	return ret;
}

/**
 * imx_detect() - Detect imx sensor
 * @imx: pointer to IMX device
 *
 * Return: 0 if successful, -EIO if sensor id does not match
 */
static int imx_detect(struct imx_dev *imx)
{
	int ret = 0;
	u16 val = 0;

	ret = imx_read_reg(imx, IMX_REG_ID, 2, &val);
	if (ret)
		return ret;

	if (val != IMX307_ID) {
		dev_err(imx->dev, "Chip ID invalid: %#x, expect %#x",
			val, IMX307_ID);
		return -ENXIO;
	}

	return 0;
}

/**
 * imx_parse_hw_config() - Parse HW configuration and check if supported
 * @imx: pointer to IMX device
 *
 * Return: 0 if successful, error code otherwise.
 */
static int imx_parse_hw_config(struct imx_dev *imx)
{
	struct fwnode_handle *fwnode = dev_fwnode(imx->dev);
	struct v4l2_fwnode_endpoint bus_cfg = {
		.bus_type = V4L2_MBUS_CSI2_DPHY
	};
	struct fwnode_handle *ep;
	unsigned long rate;
	unsigned int i;
	int ret;

	if (!fwnode)
		return -ENXIO;

	/* Request optional reset pin */
	imx->reset_gpio = devm_gpiod_get_optional(imx->dev, "reset",
						     GPIOD_OUT_LOW);
	if (IS_ERR(imx->reset_gpio)) {
		dev_err(imx->dev, "failed to get reset gpio %ld",
			PTR_ERR(imx->reset_gpio));
		return PTR_ERR(imx->reset_gpio);
	}

	/* Get sensor input clock */
	imx->inclk = camera_xclk_get(&imx->sd);
	if (!imx->inclk) {
		dev_err(imx->dev, "could not get inclk");
		return -EINVAL;
	}

	rate = clk_get_rate(imx->inclk);
	if (rate != IMX_INCLK_RATE) {
		dev_err(imx->dev, "Input clk frequency mismatch");
		return -EINVAL;
	}
	ep = fwnode_graph_get_next_endpoint(fwnode, NULL);
	if (!ep)
		return -ENXIO;

	ret = v4l2_fwnode_endpoint_alloc_parse(ep, &bus_cfg);
	fwnode_handle_put(ep);
	if (ret)
		return ret;

	if (bus_cfg.bus.mipi_csi2.num_data_lanes != IMX_NUM_DATA_LANES) {
		dev_err(imx->dev,
			"number of CSI2 data lanes %d is not supported",
			bus_cfg.bus.mipi_csi2.num_data_lanes);
		ret = -EINVAL;
		goto done_endpoint_free;
	}

	if (!bus_cfg.nr_of_link_frequencies) {
		dev_err(imx->dev, "no link frequencies defined");
		ret = -EINVAL;
		goto done_endpoint_free;
	}

	for (i = 0; i < bus_cfg.nr_of_link_frequencies; i++)
		if (bus_cfg.link_frequencies[i] == IMX_LINK_FREQ)
			goto done_endpoint_free;

	ret = -EINVAL;

done_endpoint_free:
	v4l2_fwnode_endpoint_free(&bus_cfg);

	return ret;
}

/* V4l2 subdevice ops */
static const struct v4l2_subdev_video_ops imx_video_ops = {
	.s_stream = imx_set_stream,
};

static const struct v4l2_subdev_pad_ops imx_pad_ops = {
	.init_cfg = imx_init_pad_cfg,
	.enum_mbus_code = imx_enum_mbus_code,
	.enum_frame_size = imx_enum_frame_size,
	.get_fmt = imx_get_pad_format,
	.set_fmt = imx_set_pad_format,
};

static const struct v4l2_subdev_ops imx_subdev_ops = {
	.video = &imx_video_ops,
	.pad = &imx_pad_ops,
};

/**
 * imx_power_on() - Sensor power on sequence
 * @dev: pointer to i2c device
 *
 * Return: 0 if successful, error code otherwise.
 */
static int imx_power_on(struct device *dev)
{
	struct v4l2_subdev *sd = dev_get_drvdata(dev);
	struct imx_dev *imx = sd_to_imx(sd);

	gpiod_set_value_cansleep(imx->reset_gpio, 1);

	if (clk_prepare_enable(imx->inclk)) {
		dev_err(imx->dev, "fail to enable inclk");
		gpiod_set_value_cansleep(imx->reset_gpio, 0);
		return -1;
	}
	usleep_range(20, 22);

	return 0;
}

/**
 * imx_power_off() - Sensor power off sequence
 * @dev: pointer to i2c device
 *
 * Return: 0 if successful, error code otherwise.
 */
static int imx_power_off(struct device *dev)
{
	struct v4l2_subdev *sd = dev_get_drvdata(dev);
	struct imx_dev *imx = sd_to_imx(sd);

	gpiod_set_value_cansleep(imx->reset_gpio, 0);
	clk_disable_unprepare(imx->inclk);

	return 0;
}

/**
 * imx_init_controls() - Initialize sensor subdevice controls
 * @imx: pointer to IMX device
 *
 * Return: 0 if successful, error code otherwise.
 */
static int imx_init_controls(struct imx_dev *imx)
{
	struct v4l2_ctrl_handler *ctrl_hdlr = &imx->ctrl_handler;
	const struct imx_mode *mode = imx->cur_mode;
	u32 lpfr;
	int ret;

	ret = v4l2_ctrl_handler_init(ctrl_hdlr, 6);
	if (ret)
		return ret;

	/* Serialize controls with sensor device */
	ctrl_hdlr->lock = &imx->mutex;

	/* Initialize exposure and gain */
	lpfr = mode->vblank + mode->height;
	imx->exp_ctrl = v4l2_ctrl_new_std(ctrl_hdlr,
					  &imx_ctrl_ops,
					  V4L2_CID_EXPOSURE,
					  IMX_EXPOSURE_MIN,
					  lpfr - IMX_EXPOSURE_OFFSET,
					  IMX_EXPOSURE_STEP,
					  IMX_EXPOSURE_DEFAULT);

	v4l2_ctrl_cluster(1, &imx->exp_ctrl);

	/* Read only controls */
	imx->vblank_ctrl = v4l2_ctrl_new_std(ctrl_hdlr,
					     &imx_ctrl_ops,
					     V4L2_CID_VBLANK,
					     mode->vmargin, mode->vmargin,
					     1, mode->vmargin);
	if (imx->vblank_ctrl)
		imx->vblank_ctrl->flags |= V4L2_CTRL_FLAG_READ_ONLY;

	imx->hblank_ctrl = v4l2_ctrl_new_std(ctrl_hdlr,
					     &imx_ctrl_ops,
					     V4L2_CID_HBLANK,
					     mode->hmargin, mode->hmargin,
					     1, mode->hmargin);
	if (imx->hblank_ctrl)
		imx->hblank_ctrl->flags |= V4L2_CTRL_FLAG_READ_ONLY;

	imx->pclk_ctrl = v4l2_ctrl_new_std(ctrl_hdlr,
					   &imx_ctrl_ops,
					   V4L2_CID_PIXEL_RATE,
					   mode->pclk, mode->pclk,
					   1, mode->pclk);
	if (imx->pclk_ctrl)
		imx->pclk_ctrl->flags |= V4L2_CTRL_FLAG_READ_ONLY;

	imx->link_freq_ctrl = v4l2_ctrl_new_int_menu(ctrl_hdlr,
						     &imx_ctrl_ops,
						     V4L2_CID_LINK_FREQ,
						     ARRAY_SIZE(link_freq) - 1,
						     mode->link_freq_idx,
						     link_freq);
	if (imx->link_freq_ctrl)
		imx->link_freq_ctrl->flags |= V4L2_CTRL_FLAG_READ_ONLY;

	if (ctrl_hdlr->error) {
		dev_err(imx->dev, "control init failed: %d",
			ctrl_hdlr->error);
		v4l2_ctrl_handler_free(ctrl_hdlr);
		return ctrl_hdlr->error;
	}

	imx->sd.ctrl_handler = ctrl_hdlr;

	return 0;
}

/**
 * imx_probe() - I2C client device binding
 * @client: pointer to i2c client device
 *
 * Return: 0 if successful, error code otherwise.
 */
static int imx_probe(struct i2c_client *client)
{
	struct imx_dev *imx;
	int ret;

	imx = devm_kzalloc(&client->dev, sizeof(struct imx_dev), GFP_KERNEL);
	if (!imx)
		return -ENOMEM;

	imx->dev = &client->dev;

	/* Initialize subdev */
	v4l2_i2c_subdev_init(&imx->sd, client, &imx_subdev_ops);

	ret = imx_parse_hw_config(imx);
	if (ret) {
		dev_err(imx->dev, "HW configuration is not supported");
		return ret;
	}

	mutex_init(&imx->mutex);

	ret = imx_power_on(imx->dev);
	if (ret) {
		dev_err(imx->dev, "failed to power-on the sensor");
		goto error_mutex_destroy;
	}

	/* Check module identity */
	ret = imx_detect(imx);
	if (ret) {
		dev_err(imx->dev, "failed to find sensor: %d", ret);
		goto error_power_off;
	}

	/* Set default mode to max resolution */
	imx->cur_mode = &supported_mode[IMX307_MODE_DEFAULT];
	imx->vblank = imx->cur_mode->vblank;

	ret = imx_init_controls(imx);
	if (ret) {
		dev_err(imx->dev, "failed to init controls: %d", ret);
		goto error_power_off;
	}

	/* Initialize subdev */
	imx->sd.flags |= V4L2_SUBDEV_FL_HAS_DEVNODE;
	imx->sd.entity.function = MEDIA_ENT_F_CAM_SENSOR;

	/* Initialize source pad */
	imx->pad.flags = MEDIA_PAD_FL_SOURCE;
	ret = media_entity_pads_init(&imx->sd.entity, 1, &imx->pad);
	if (ret) {
		dev_err(imx->dev, "failed to init entity pads: %d", ret);
		goto error_handler_free;
	}

	ret = v4l2_async_register_subdev_sensor(&imx->sd);
	if (ret < 0) {
		dev_err(imx->dev,
			"failed to register async subdev: %d", ret);
		goto error_media_entity;
	}

	pm_runtime_set_active(imx->dev);
	pm_runtime_enable(imx->dev);
	pm_runtime_idle(imx->dev);

	return 0;

error_media_entity:
	media_entity_cleanup(&imx->sd.entity);
error_handler_free:
	v4l2_ctrl_handler_free(imx->sd.ctrl_handler);
error_power_off:
	imx_power_off(imx->dev);
error_mutex_destroy:
	mutex_destroy(&imx->mutex);

	return ret;
}

/**
 * imx_remove() - I2C client device unbinding
 * @client: pointer to I2C client device
 *
 * Return: 0 if successful, error code otherwise.
 */
static void imx_remove(struct i2c_client *client)
{
	struct v4l2_subdev *sd = i2c_get_clientdata(client);
	struct imx_dev *imx = sd_to_imx(sd);

	v4l2_async_unregister_subdev(sd);
	media_entity_cleanup(&sd->entity);
	v4l2_ctrl_handler_free(sd->ctrl_handler);

	pm_runtime_disable(&client->dev);
	if (!pm_runtime_status_suspended(&client->dev))
		imx_power_off(&client->dev);
	pm_runtime_set_suspended(&client->dev);

	mutex_destroy(&imx->mutex);
}

static const struct dev_pm_ops imx_pm_ops = {
	SET_RUNTIME_PM_OPS(imx_power_off, imx_power_on, NULL)
};

static const struct of_device_id imx_of_match[] = {
	{ .compatible = "sony,imx307" },
	{ }
};

MODULE_DEVICE_TABLE(of, imx_of_match);

static struct i2c_driver imx_driver = {
	.probe = imx_probe,
	.remove = imx_remove,
	.driver = {
		.name = "imx307",
		.pm = &imx_pm_ops,
		.of_match_table = imx_of_match,
	},
};

module_i2c_driver(imx_driver);

MODULE_DESCRIPTION("Sony IMX307 sensor driver");
MODULE_LICENSE("GPL");
