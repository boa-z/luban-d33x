// SPDX-License-Identifier: GPL-2.0-only
/*
 * The common API of Camera driver.
 *
 * Copyright (C) 2020-2025 ArtInChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#include <asm/unaligned.h>

#include <linux/clk.h>
#include <linux/of.h>

#include "camera.h"

void camera_lock(struct v4l2_subdev *sd)
{
	struct i2c_client *client = v4l2_get_subdevdata(sd);

	i2c_mark_adapter_suspended(client->adapter);
}

void camera_unlock(struct v4l2_subdev *sd)
{
	struct i2c_client *client = v4l2_get_subdevdata(sd);

	i2c_mark_adapter_resumed(client->adapter);
}

/* The max length of reg is 2 (sizeof(u16))
   The max length of data is 4 (sizeof(u32))
   */
int camera_read_reg(struct v4l2_subdev *sd, u16 reg, u32 addr_len,
		    u8 *val, u32 data_len)
{
	struct i2c_client *client = v4l2_get_subdevdata(sd);
	struct i2c_msg msgs[2] = {0};
	u8 addr_buf[2] = {0};
	u8 data_buf[4] = {0};
	u32 val32 = 0;
	int ret;

	if (WARN_ON(addr_len > 2))
		return -EINVAL;

	if (WARN_ON(data_len > 4))
		return -EINVAL;

	if (unlikely(!val)) {
		cam_err("Invalid data address\n");
		return -EINVAL;
	}

	if (addr_len == 2)
		put_unaligned_be16(reg, addr_buf);
	else
		addr_buf[0] = (u8)(reg & 0xff);

	/* Write register address */
	msgs[0].addr = client->addr;
	msgs[0].flags = client->flags;
	msgs[0].len = addr_len;
	msgs[0].buf = addr_buf;

	/* Read data from register */
	msgs[1].addr = client->addr;
	msgs[1].flags = client->flags | I2C_M_RD;
	msgs[1].len = data_len;
	msgs[1].buf = data_buf;

	ret = i2c_transfer(client->adapter, msgs, ARRAY_SIZE(msgs));
	if (ret != ARRAY_SIZE(msgs))
		return -EIO;

	if (data_len > 1) {
		val32 = get_unaligned_le32(data_buf);
		memcpy(val, &val32, data_len);
	} else {
		*val = data_buf[0];
	}

	return 0;
}

/* The max length of reg is 2 (sizeof(u16))
   The max length of data is 4 (sizeof(u32))
   */
int camera_write_reg(struct v4l2_subdev *sd, u16 reg, u32 addr_len,
		     u32 val, u32 data_len)
{
	struct i2c_client *client = v4l2_get_subdevdata(sd);
	u32 len = addr_len + data_len;
	u8 buf[6] = {0};

	if (WARN_ON(addr_len > 2))
		return -EINVAL;

	if (WARN_ON(data_len > 4))
		return -EINVAL;

	if (addr_len == 2)
		put_unaligned_be16(reg, buf);
	else
		buf[0] = (u8)(reg & 0xff);

	put_unaligned_le32(val, buf + addr_len);
	if (i2c_master_send(client, buf, len) != len)
		return -EIO;

	return 0;
}

int camera_read_reg_a8_d8(struct v4l2_subdev *sd, u8 reg, u8 *val)
{
	u16 reg16 = reg;

	return camera_read_reg(sd, reg16, 1, val, 1);
}

int camera_write_reg_a8_d8(struct v4l2_subdev *sd, u8 reg, u8 val)
{
	u16 reg16 = reg;
	u32 val32 = val;

	return camera_write_reg(sd, reg16, 1, val32, 1);
}

int camera_read_reg_a8_d16(struct v4l2_subdev *sd, u8 reg, u16 *val)
{
	u16 reg16 = reg;

	return camera_read_reg(sd, reg16, 1, (u8 *)val, 2);
}

int camera_write_reg_a8_d16(struct v4l2_subdev *sd, u8 reg, u16 val)
{
	u16 reg16 = reg;
	u32 val32 = val;

	return camera_write_reg(sd, reg16, 1, val32, 2);
}

int camera_read_reg_a16_d8(struct v4l2_subdev *sd, u16 reg, u8 *val)
{
	return camera_read_reg(sd, reg, 2, val, 1);
}

int camera_write_reg_a16_d8(struct v4l2_subdev *sd, u16 reg, u8 val)
{
	u32 val32 = val;

	return camera_write_reg(sd, reg, 2, val32, 1);
}

int camera_read_reg_a16_d16(struct v4l2_subdev *sd, u16 reg, u16 *val)
{
	return camera_read_reg(sd, reg, 2, (u8 *)val, 2);
}

int camera_write_reg_a16_d16(struct v4l2_subdev *sd, u16 reg, u16 val)
{
	u32 val32 = val;

	return camera_write_reg(sd, reg, 2, val32, 2);
}

struct clk *camera_xclk_get(struct v4l2_subdev *sd)
{
	struct i2c_client *client = NULL;
	struct device *dev = NULL;
	struct clk *xclk = NULL;
	u32 xclk_freq = 0;

	if (!sd)
		return NULL;

	client = v4l2_get_subdevdata(sd);
	if (!client)
		return NULL;

	dev = &client->dev;
	xclk = devm_clk_get(dev, "xclk");
	if (IS_ERR(xclk)) {
		cam_err("Failed to get xclk\n");
		return NULL;
	}

	if (!of_property_read_u32(dev->of_node, "clock-rate", &xclk_freq))
		clk_set_rate(xclk, xclk_freq);

	return xclk;
}

const struct camera_mode *camera_find_mode(struct camera_mode *modes, u32 mode_num,
					   int width, int height, bool nearest)
{
	const struct camera_mode *mode;

	if (!modes || !width || !height)
		return NULL;

	mode = v4l2_find_nearest_size(modes, mode_num,
				      width, height, width, height);
	if (!mode ||
	    (!nearest &&
	     (mode->width != width || mode->height != height)))
		return NULL;

	return mode;
}

const struct camera_pixfmt *camera_code_to_pixfmt(struct camera_pixfmt *fmts,
						  u32 fmt_num, u32 code)
{
	int i;

	for (i = 0; i < fmt_num; i++) {
		if (fmts[i].code == code)
			return &fmts[i];
	}

	return &fmts[0];
}

u32 camera_code_to_bpp(struct camera_pixfmt *fmts, u32 fmt_num, u32 code)
{
	const struct camera_pixfmt *format;

	format = camera_code_to_pixfmt(fmts, fmt_num, code);
	return format->bpp;
}

void camera_fill_mbus_format(struct v4l2_mbus_framefmt *fmt,
			     u32 width, u32 height,
			     u32 code, u32 colorspace, u32 field)
{
	fmt->width        = width;
	fmt->height       = height;
	fmt->code         = code;
	fmt->field        = field;
	fmt->colorspace   = colorspace;
	fmt->ycbcr_enc    = V4L2_MAP_YCBCR_ENC_DEFAULT(fmt->colorspace);
	fmt->quantization = V4L2_QUANTIZATION_FULL_RANGE;
	fmt->xfer_func    = V4L2_MAP_XFER_FUNC_DEFAULT(fmt->colorspace);
}

int camera_parse_fwnode(struct device *dev, struct v4l2_fwnode_endpoint *ep)
{
	struct fwnode_handle *endpoint = NULL;
	int ret = 0;

	if (!dev || !ep)
		return -EINVAL;

	endpoint = fwnode_graph_get_next_endpoint(dev_fwnode(dev), NULL);
	if (!endpoint) {
		dev_err(dev, "endpoint node not found\n");
		return -EINVAL;
	}

	ret = v4l2_fwnode_endpoint_parse(endpoint, ep);
	fwnode_handle_put(endpoint);
	if (ret) {
		dev_err(dev, "Could not parse endpoint\n");
		return ret;
	}
	return 0;
}

int camera_subdev_init(struct v4l2_subdev *sd, struct i2c_client *client,
		       const struct v4l2_subdev_ops *ops,
		       struct media_pad *pad)
{
	if (!sd || !ops || !pad)
		return -EINVAL;

	if (client) {
		v4l2_i2c_subdev_init(sd, client, ops);
	} else {
		v4l2_subdev_init(sd, ops);
	}
	sd->flags |= V4L2_SUBDEV_FL_HAS_DEVNODE | V4L2_SUBDEV_FL_HAS_EVENTS;
	pad->flags = MEDIA_PAD_FL_SOURCE;
	sd->entity.function = MEDIA_ENT_F_CAM_SENSOR;

	return media_entity_pads_init(&sd->entity, 1, pad);
}

void camera_subdev_deinit(struct v4l2_subdev *sd, struct v4l2_ctrl_handler *ctrl)
{
	if (!sd)
		return;

	v4l2_async_unregister_subdev(sd);
	media_entity_cleanup(&sd->entity);
	if (ctrl)
		v4l2_ctrl_handler_free(ctrl);
}
