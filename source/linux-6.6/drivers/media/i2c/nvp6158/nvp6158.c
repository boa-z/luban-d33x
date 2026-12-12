// SPDX-License-Identifier: GPL-2.0-only
/*
 * NVP6158/6158C Video Decoder Driver (Lite)
 *
 * Uses register tables from RTOS SDK for mode configuration.
 * Each (resolution × bus_type × fps × mux) combination maps to
 * a pre-defined register array.
 *
 * Copyright (C) 2025-2026 ArtInChip Technology Co., Ltd.
 * Author: Matteo <duanmt@artinchip.com>
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/pm_runtime.h>
#include <linux/slab.h>
#include <linux/videodev2.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-device.h>
#include <media/v4l2-mediabus.h>
#include <media/v4l2-subdev.h>

#include "camera.h"
#include "nvp6158_regs.h"

#define SENSOR_NAME		"nvp6158"
#define SENSOR_I2C_ADDR		0x64
#define SENSOR_CHIP_ID		0xA0

#define NVP6158_MEDIA_BUS_MASK	(V4L2_MBUS_PARALLEL | V4L2_MBUS_BT656)

/*
 * Default mode: 720H PAL BT656 1mux
 * Uses _TEST_PATTERN_ON_ for self-test mode by default.
 */
#define NVP6158_DFT_WIDTH	PAL_WIDTH
#define NVP6158_DFT_HEIGHT	PAL_HEIGHT
#define NVP6158_DFT_CODE	MEDIA_BUS_FMT_UYVY8_2X8
#define NVP6158_DFT_FPS		25
#define NVP6158_DFT_MUX		1

struct nvp6158_dev {
	struct device		*dev;
	struct v4l2_subdev	sd;
	struct media_pad	pad;
	struct v4l2_ctrl_handler	ctrl_hdl;
	struct v4l2_fwnode_endpoint	ep;

	struct gpio_desc	*resetb_gpio;
	u32			ch_num;		/* 1/2/4 from DT */

	struct v4l2_mbus_framefmt	mbus_fmt;
	const struct nvp6158_mode	*cur_mode;
	struct mutex		lock;

	bool			streaming;
	bool			chip_inited;	/* chip-level init done */
};

static inline struct nvp6158_dev *to_nvp_dev(struct v4l2_subdev *sd)
{
	return container_of(sd, struct nvp6158_dev, sd);
}

/*
 * sysfs: ch_num attribute for runtime override
 * Usage: echo [1|2|4] > /sys/bus/i2c/devices/<dev>/ch_num
 */
static ssize_t ch_num_show(struct device *dev,
			   struct device_attribute *attr, char *buf)
{
	struct v4l2_subdev *sd = dev_get_drvdata(dev);
	struct nvp6158_dev *sensor = to_nvp_dev(sd);

	return sysfs_emit(buf, "%u\n", sensor->ch_num);
}

static ssize_t ch_num_store(struct device *dev,
			    struct device_attribute *attr,
			    const char *buf, size_t count)
{
	struct v4l2_subdev *sd = dev_get_drvdata(dev);
	struct nvp6158_dev *sensor = to_nvp_dev(sd);
	u32 val;
	int ret;

	ret = kstrtou32(buf, 10, &val);
	if (ret)
		return ret;

	if (val != 1 && val != 2 && val != 4) {
		dev_err(dev, "Invalid ch_num %u, must be 1/2/4\n", val);
		return -EINVAL;
	}

	dev_info(dev, "ch_num changed %u -> %u\n", sensor->ch_num, val);
	sensor->ch_num = val;

	return count;
}
static DEVICE_ATTR_RW(ch_num);

/* ===================================================================
 * I2C register access
 * =================================================================== */

static int nvp6158_write_reg(struct v4l2_subdev *sd, u8 reg, u8 val)
{
	return camera_write_reg_a8_d8(sd, reg, val);
}

static int nvp6158_read_reg(struct v4l2_subdev *sd, u8 reg, u8 *val)
{
	return camera_read_reg_a8_d8(sd, reg, val);
}

static int nvp6158_write_array(struct v4l2_subdev *sd,
			       struct reg8_info *regs, u32 num)
{
	int ret;
	u32 i;

	for (i = 0; i < num; i++) {
		ret = nvp6158_write_reg(sd, regs[i].reg, regs[i].val);
		if (ret) {
			v4l2_err(sd, "write reg 0x%02x=0x%02x failed: %d\n",
				 regs[i].reg, regs[i].val, ret);
			return ret;
		}
	}
	return 0;
}

/* ===================================================================
 * Chip detection
 * =================================================================== */

static int nvp6158_check_id(struct v4l2_subdev *sd, u8 *chip_id)
{
	u8 id, rev;

	/* Switch to bank 0, read chip ID and revision */
	nvp6158_write_reg(sd, 0xFF, 0x00);
	if (nvp6158_read_reg(sd, 0xF4, &id) ||
	    nvp6158_read_reg(sd, 0xF5, &rev))
		return -EIO;

	switch (id) {
	case 0xA1:
		v4l2_info(sd, "NVP6158 detected (rev 0x%02x)\n", rev);
		break;
	case 0xA0:
		v4l2_info(sd, "NVP6158C/6158B detected (rev 0x%02x)\n", rev);
		break;
	case 0xC1:
		v4l2_info(sd, "NVP6168 detected (rev 0x%02x)\n", rev);
		break;
	case 0xC0:
		v4l2_info(sd, "NVP6168C detected (rev 0x%02x)\n", rev);
		break;
	default:
		v4l2_err(sd, "Unknown chip ID: 0x%02x\n", id);
		return -ENODEV;
	}

	*chip_id = id;
	return 0;
}

/* ===================================================================
 * Mode management
 * =================================================================== */

static const struct nvp6158_mode *nvp6158_lookup_mode(u32 width, u32 height,
						      u32 code, u32 fps, u32 mux)
{
	const struct nvp6158_mode *best = NULL;
	int i;

	/* Exact match first */
	best = nvp6158_find_mode(width, height, code, fps, mux);
	if (best)
		return best;

	pr_info("NVP6158: No exact match, trying nearest match\n");
	/*
	 * Fallback: try nearest match.
	 * Try same resolution with different mux, then same mux with
	 * different resolution, etc.
	 */
	for (i = 0; i < ARRAY_SIZE(nvp6158_modes); i++) {
		const struct nvp6158_mode *m = &nvp6158_modes[i];

		/* First priority: match code and fps */
		if (m->mbus_code != code || m->mux != mux)
			continue;

		/* Second priority: match width & height */
		if (m->width == width && m->height == height)
			return m;
	}
	pr_err("NVP6158: No matched mode found\n");

	return best;
}

static int nvp6158_apply_mode(struct v4l2_subdev *sd,
			      const struct nvp6158_mode *mode)
{
	return nvp6158_write_array(sd, mode->regs, mode->reg_num);
}

/* ===================================================================
 * V4L2 subdev core ops
 * =================================================================== */

static int nvp_s_power(struct v4l2_subdev *sd, int on)
{
	struct nvp6158_dev *sensor = to_nvp_dev(sd);

	if (on) {
		gpiod_set_value_cansleep(sensor->resetb_gpio, 1);
		usleep_range(100, 120);
		gpiod_set_value_cansleep(sensor->resetb_gpio, 0);
		usleep_range(100, 120);
		gpiod_set_value_cansleep(sensor->resetb_gpio, 1);
	} else {
		gpiod_set_value_cansleep(sensor->resetb_gpio, 0);
	}
	usleep_range(1000, 1200);
	return 0;
}

static int nvp_reset(struct v4l2_subdev *sd, u32 val)
{
	struct nvp6158_dev *sensor = to_nvp_dev(sd);

	gpiod_set_value_cansleep(sensor->resetb_gpio, 0);
	usleep_range(5000, 6000);
	gpiod_set_value_cansleep(sensor->resetb_gpio, 1);
	usleep_range(5000, 6000);
	return 0;
}

static const struct v4l2_subdev_core_ops nvp_core_ops = {
	.s_power = nvp_s_power,
	.reset = nvp_reset,
};

/* ===================================================================
 * V4L2 subdev video ops
 * =================================================================== */

static int nvp_s_stream(struct v4l2_subdev *sd, int enable)
{
	struct nvp6158_dev *sensor = to_nvp_dev(sd);
	int ret;

	mutex_lock(&sensor->lock);

	if (enable) {
		v4l2_info(sd, "Start streaming: %dx%d@%d code=0x%x mux=%d\n",
			  sensor->cur_mode->width, sensor->cur_mode->height,
			  sensor->cur_mode->fps, sensor->cur_mode->mbus_code,
			  sensor->cur_mode->mux);

		ret = nvp6158_apply_mode(sd, sensor->cur_mode);
		if (ret) {
			v4l2_err(sd, "Failed to apply mode: %d\n", ret);
			mutex_unlock(&sensor->lock);
			return ret;
		}
		sensor->chip_inited = true;
	} else {
		v4l2_info(sd, "Stop streaming\n");
	}

	sensor->streaming = enable;
	mutex_unlock(&sensor->lock);
	return 0;
}

static const struct v4l2_subdev_video_ops nvp_video_ops = {
	.s_stream = nvp_s_stream,
};

/* ===================================================================
 * V4L2 subdev pad ops
 * =================================================================== */

static int nvp_enum_mbus_code(struct v4l2_subdev *sd,
			      struct v4l2_subdev_state *sd_state,
			      struct v4l2_subdev_mbus_code_enum *code)
{
	switch (code->index) {
	case 0:
		code->code = MEDIA_BUS_FMT_UYVY8_2X8; /* BT656 */
		return 0;
	case 1:
		code->code = MEDIA_BUS_FMT_UYVY8_1X16; /* BT1120 */
		return 0;
	default:
		return -EINVAL;
	}
}

/*
 * Collect unique resolutions from the mode table.
 * For each resolution, report it once (width/height).
 */
static int nvp_enum_frame_size(struct v4l2_subdev *sd,
			       struct v4l2_subdev_state *sd_state,
			       struct v4l2_subdev_frame_size_enum *fse)
{
	/* Maps of already-reported resolutions */
	static const u32 reported[][2] = {
		{HD_1080_WIDTH, HD_1080_HEIGHT},
		{HD_720_WIDTH, HD_720_HEIGHT},
		{PAL_WIDTH, PAL_HEIGHT},
		{NTSC_WIDTH, NTSC_HEIGHT},
	};
	u32 num = ARRAY_SIZE(reported);

	if (fse->pad != 0)
		return -EINVAL;

	/* Only BT656 and BT1120 supported */
	if (fse->code != MEDIA_BUS_FMT_UYVY8_2X8 &&
	    fse->code != MEDIA_BUS_FMT_UYVY8_1X16)
		return -EINVAL;

	if (fse->index >= num)
		return -EINVAL;

	fse->min_width = reported[fse->index][0];
	fse->max_width = reported[fse->index][0];
	fse->min_height = reported[fse->index][1];
	fse->max_height = reported[fse->index][1];
	return 0;
}

static int nvp_get_fmt(struct v4l2_subdev *sd,
		       struct v4l2_subdev_state *state,
		       struct v4l2_subdev_format *format)
{
	struct nvp6158_dev *sensor = to_nvp_dev(sd);
	struct v4l2_mbus_framefmt *fmt;

	if (format->pad != 0)
		return -EINVAL;

	mutex_lock(&sensor->lock);

	if (format->which == V4L2_SUBDEV_FORMAT_TRY)
		fmt = v4l2_subdev_get_try_format(sd, state, format->pad);
	else
		fmt = &sensor->mbus_fmt;

	format->format = *fmt;

	mutex_unlock(&sensor->lock);
	return 0;
}

static int nvp_set_fmt(struct v4l2_subdev *sd,
		       struct v4l2_subdev_state *state,
		       struct v4l2_subdev_format *format)
{
	struct nvp6158_dev *sensor = to_nvp_dev(sd);
	struct v4l2_mbus_framefmt *fmt = &format->format;
	const struct nvp6158_mode *new_mode;
	int ret = 0;

	if (format->pad != 0)
		return -EINVAL;

	mutex_lock(&sensor->lock);

	new_mode = nvp6158_lookup_mode(fmt->width, fmt->height,
				       fmt->code, NVP6158_DFT_FPS,
				       sensor->ch_num);
	if (!new_mode) {
		v4l2_err(sd, "No mode for %dx%d code=0x%x mux=%d\n",
			 fmt->width, fmt->height, fmt->code, sensor->ch_num);
		ret = -EINVAL;
		goto out;
	}

	v4l2_info(sd, "Set format: %dx%d code=0x%x → %s\n",
		  fmt->width, fmt->height, fmt->code, new_mode->desc);

	if (format->which == V4L2_SUBDEV_FORMAT_TRY) {
		struct v4l2_mbus_framefmt *try_fmt =
			v4l2_subdev_get_try_format(sd, state, 0);
		camera_fill_mbus_format(try_fmt, new_mode->width, new_mode->height,
					new_mode->mbus_code, V4L2_COLORSPACE_SRGB,
					V4L2_FIELD_NONE);
		goto out;
	}

	/* Update active format */
	sensor->cur_mode = new_mode;
	camera_fill_mbus_format(&sensor->mbus_fmt, new_mode->width, new_mode->height,
				new_mode->mbus_code, V4L2_COLORSPACE_SRGB,
				V4L2_FIELD_NONE);

	/* If already streaming, apply new mode immediately */
	if (sensor->streaming && sensor->chip_inited) {
		ret = nvp6158_apply_mode(sd, new_mode);
		if (ret)
			v4l2_err(sd, "Mode switch failed: %d\n", ret);
	}

out:
	mutex_unlock(&sensor->lock);
	return ret;
}

static const struct v4l2_subdev_pad_ops nvp_pad_ops = {
	.enum_mbus_code		= nvp_enum_mbus_code,
	.enum_frame_size	= nvp_enum_frame_size,
	.get_fmt		= nvp_get_fmt,
	.set_fmt		= nvp_set_fmt,
};

static const struct v4l2_subdev_ops nvp_sd_ops = {
	.core	= &nvp_core_ops,
	.video	= &nvp_video_ops,
	.pad	= &nvp_pad_ops,
};

/* ===================================================================
 * Device tree parsing
 * =================================================================== */

static int nvp_parse_dt(struct device *dev, struct nvp6158_dev *sensor)
{
	struct fwnode_handle *ep;
	u32 val = 0;

	sensor->resetb_gpio = devm_gpiod_get_optional(dev, "reset",
						      GPIOD_OUT_HIGH);
	if (IS_ERR(sensor->resetb_gpio)) {
		dev_err(dev, "Failed to get reset GPIO\n");
		return PTR_ERR(sensor->resetb_gpio);
	}

	sensor->ch_num = 1;
	ep = fwnode_graph_get_next_endpoint(dev_fwnode(dev), NULL);
	if (!ep) {
		dev_err(dev, "No endpoint node found\n");
		return -EINVAL;
	}

	if (!fwnode_property_read_u32(ep, "demux_ch_num", &val)) {
		if (val != 1 && val != 2 && val != 4) {
			dev_err(dev, "Invalid demux_ch_num %d\n", val);
			fwnode_handle_put(ep);
			return -EINVAL;
		}
		sensor->ch_num = val;
	}

	fwnode_handle_put(ep);
	return 0;
}

/* ===================================================================
 * I2C driver probe / remove
 * =================================================================== */

static int nvp_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct nvp6158_dev *sensor;
	const struct nvp6158_mode *dft_mode;
	u32 dft_code = NVP6158_DFT_CODE;
	u8 chip_id;
	int ret;

	sensor = devm_kzalloc(dev, sizeof(*sensor), GFP_KERNEL);
	if (!sensor)
		return -ENOMEM;

	/* Parse DT bus config */
	if (camera_parse_fwnode(dev, &sensor->ep))
		return -EINVAL;

	if (sensor->ep.bus_type != V4L2_MBUS_PARALLEL &&
	    sensor->ep.bus_type != V4L2_MBUS_BT656) {
		dev_err(dev, "Unsupported bus type %d\n", sensor->ep.bus_type);
		return -EINVAL;
	}

	if (nvp_parse_dt(dev, sensor))
		return -EINVAL;

	sensor->dev = dev;
	mutex_init(&sensor->lock);

	/* Setup V4L2 subdev */
	v4l2_i2c_subdev_init(&sensor->sd, client, &nvp_sd_ops);
	sensor->sd.flags |= V4L2_SUBDEV_FL_HAS_DEVNODE;
	sensor->pad.flags = MEDIA_PAD_FL_SOURCE;
	ret = media_entity_pads_init(&sensor->sd.entity, 1, &sensor->pad);
	if (ret < 0) {
		dev_err(dev, "Failed to init media pads: %d\n", ret);
		goto err_mutex;
	}

	/* Power on and detect chip */
	ret = nvp_s_power(&sensor->sd, 1);
	if (ret)
		goto err_entity;

	ret = nvp6158_check_id(&sensor->sd, &chip_id);
	if (ret)
		goto err_power;

	/* Derive default media bus code from DT bus type */
	if (sensor->ep.bus_type == V4L2_MBUS_BT656 &&
	    sensor->ep.bus.parallel.bus_width == 16) {
		dev_info(dev, "Enable BT1120\n");
	}

	/* Find default mode */
	dft_mode = nvp6158_lookup_mode(NVP6158_DFT_WIDTH, NVP6158_DFT_HEIGHT,
				       dft_code, NVP6158_DFT_FPS,
				       sensor->ch_num);
	if (!dft_mode) {
		dev_err(dev, "Default mode not found for %dx%d mux=%d\n",
			NVP6158_DFT_WIDTH, NVP6158_DFT_HEIGHT, sensor->ch_num);
		ret = -EINVAL;
		goto err_power;
	}

	sensor->cur_mode = dft_mode;
	camera_fill_mbus_format(&sensor->mbus_fmt,
				dft_mode->width, dft_mode->height,
				dft_mode->mbus_code,
				V4L2_COLORSPACE_SRGB, V4L2_FIELD_NONE);

	/* Setup runtime PM */
	pm_runtime_set_active(dev);
	pm_runtime_get_noresume(dev);
	pm_runtime_enable(dev);

	/* Register async subdev */
	ret = v4l2_async_register_subdev_sensor(&sensor->sd);
	if (ret < 0) {
		dev_err(dev, "Async register failed: %d\n", ret);
		goto err_pm;
	}

	pm_runtime_set_autosuspend_delay(dev, 1000);
	pm_runtime_use_autosuspend(dev);
	pm_runtime_mark_last_busy(dev);
	pm_runtime_put_autosuspend(dev);

	/* Create sysfs attribute for runtime ch_num override */
	ret = device_create_file(dev, &dev_attr_ch_num);
	if (ret)
		dev_warn(dev, "Failed to create ch_num sysfs: %d\n", ret);

	dev_info(dev, "%s loaded, default: %s\n", SENSOR_NAME, dft_mode->desc);
	return 0;

err_pm:
	pm_runtime_put_noidle(dev);
	pm_runtime_disable(dev);
err_power:
	nvp_s_power(&sensor->sd, 0);
err_entity:
	media_entity_cleanup(&sensor->sd.entity);
err_mutex:
	mutex_destroy(&sensor->lock);
	return ret;
}

static void nvp_remove(struct i2c_client *client)
{
	struct v4l2_subdev *sd = i2c_get_clientdata(client);
	struct nvp6158_dev *sensor = to_nvp_dev(sd);

	device_remove_file(&client->dev, &dev_attr_ch_num);
	v4l2_async_unregister_subdev(sd);
	pm_runtime_disable(&client->dev);
	nvp_s_power(sd, 0);
	media_entity_cleanup(&sd->entity);
	mutex_destroy(&sensor->lock);
}

static const struct i2c_device_id nvp6158_id[] = {
	{ SENSOR_NAME, 0 },
	{}
};
MODULE_DEVICE_TABLE(i2c, nvp6158_id);

static const struct of_device_id nvp6158_of_match[] = {
	{ .compatible = "nextchip,nvp6158c" },
	{}
};
MODULE_DEVICE_TABLE(of, nvp6158_of_match);

static struct i2c_driver nvp_i2c_driver = {
	.driver = {
		.name		= SENSOR_NAME,
		.of_match_table	= nvp6158_of_match,
	},
	.probe		= nvp_probe,
	.remove		= nvp_remove,
	.id_table	= nvp6158_id,
};

module_i2c_driver(nvp_i2c_driver);

MODULE_DESCRIPTION("NVP6158 Video Decoder Driver (Lite)");
MODULE_AUTHOR("Matteo <duanmt@artinchip.com>");
MODULE_LICENSE("GPL");
