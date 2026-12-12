// SPDX-License-Identifier: GPL-2.0-only
/*
 * The main part of ArtInChip DVP controller driver.
 *
 * Copyright (C) 2020-2026 ArtInChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#include <linux/clk.h>
#include <linux/clk-provider.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/of_graph.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>
#include <linux/reset.h>
#include <linux/videodev2.h>

#include <media/v4l2-dev.h>
#include <media/v4l2-device.h>
#include <media/v4l2-fwnode.h>
#include <media/v4l2-ioctl.h>
#include <media/v4l2-mediabus.h>

#include <media/videobuf2-core.h>
#include <media/videobuf2-dma-contig.h>

#include "aic_dvp.h"

static const struct media_entity_operations aic_dvp_video_entity_ops = {
	.link_validate = v4l2_subdev_link_validate,
};

static ssize_t buflist_show(struct device *dev,
			    struct device_attribute *devattr,
			    char *buf)
{
	int i, c, len = 0;
	struct aic_dvp *dvp = dev_get_drvdata(dev);
	struct aic_dvp_vdev *dvp_vdev = NULL;
	struct vb2_buffer *vb;
	static const char *str[] = {"Dequeued", "In_request", "Preparing",
				    "Queued", "Active", "Done", "Error"};

	for (c = 0; c < dvp->ch_num; c++) {
		len += sysfs_emit_at(buf, len, "In DVP ch%d buf_list, the current buf:\n", c);
		dvp_vdev = dvp->dvp_vdev[c];
		for (i = 0; i < DVP_MAX_BUF; i++) {
			if (!dvp_vdev->vbuf[i]) {
				len += sysfs_emit_at(buf, len, "[%d]: Empty\n", i);
				continue;
			}

			len += sysfs_emit_at(buf, len, "[%d]: index %d, sequence %d\n",
				i, dvp_vdev->vbuf[i]->vb2_buf.index,
				dvp_vdev->vbuf[i]->sequence);
		}

		len += sysfs_emit_at(buf, len, "\nIn V4L2 Q-buf list:\n");
		if (list_empty(&dvp_vdev->queue.queued_list)) {
			len += sysfs_emit_at(buf, len, "Empty\n");
		} else {
			list_for_each_entry(vb, &dvp_vdev->queue.queued_list, queued_entry)
				len += sysfs_emit_at(buf, len, "[%d], State: %s\n",
					vb->index, str[vb->state]);
		}

		len += sysfs_emit_at(buf, len, "\nIn V4L2 DQ-buf list:\n");
		if (list_empty(&dvp_vdev->queue.done_list)) {
			len += sysfs_emit_at(buf, len, "Empty\n");
		} else {
			list_for_each_entry(vb, &dvp_vdev->queue.done_list, done_entry)
				len += sysfs_emit_at(buf, len, "[%d], State: %s\n",
					vb->index, str[vb->state]);
		}
	}

	return len;
}
static DEVICE_ATTR_RO(buflist);

static ssize_t version_show(struct device *dev,
				struct device_attribute *devattr,
				char *buf)
{
	const char *compatible;
	const char *ver;

	compatible = of_get_property(dev->of_node, "compatible", NULL);
	if (!compatible)
		return sysfs_emit(buf, "unknown\n");

	/* compatible format: "artinchip,aic-dvp-vX.Y" */
	ver = strrchr(compatible, '-');
	if (!ver || *(ver + 1) == '\0' || *(ver + 2) == '\0')
		return sysfs_emit(buf, "unknown\n");

	return sysfs_emit(buf, "%s\n", ver + 2);
}
static DEVICE_ATTR_RO(version);

static ssize_t stat_show(struct device *dev,
			 struct device_attribute *devattr,
			 char *buf)
{
	struct aic_dvp *dvp = dev_get_drvdata(dev);
	struct aic_dvp_vdev *dvp_vdev = NULL;
	struct aic_dvp_stat *cur;
	int c, len = 0;

	for (c = 0; c < dvp->ch_num; c++) {
		dvp_vdev = dvp->dvp_vdev[c];
		if (!dvp_vdev)
			continue;

		cur = &dvp_vdev->stat;
		len += scnprintf(buf + len, PAGE_SIZE - len,
			"[DVP%d]: Dn %d, Up %d/%d, Dp %d(V %d - H %d), Nob %d, Fu %d, XY %d\n",
			c, cur->done, cur->sequence, cur->update,
			cur->drop, cur->ver_chg, cur->hor_chg,
			cur->no_buf, cur->full, cur->xy_code_err);
	}

	return len;
}
static DEVICE_ATTR_RO(stat);

static ssize_t frame_offset_show(struct device *dev,
				 struct device_attribute *devattr,
				 char *buf)
{
	struct aic_dvp *dvp = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%u\n", dvp->frame_offset);
}

static ssize_t frame_offset_store(struct device *dev,
				  struct device_attribute *devattr,
				  const char *buf, size_t count)
{
	struct aic_dvp *dvp = dev_get_drvdata(dev);
	struct aic_dvp_vdev *dvp_vdev;
	unsigned long flags;
	u32 val;
	int c;

	if (kstrtou32(buf, 0, &val))
		return -EINVAL;

	if (val > DVP_OUT_FRA_NUM_MASK)
		return -EINVAL;

	dvp->frame_offset = val;

	/* Apply to the channels that are already streaming */
	for (c = 0; c < dvp->ch_num; c++) {
		dvp_vdev = dvp->dvp_vdev[c];
		if (!dvp_vdev || !dvp_vdev->streaming)
			continue;

		spin_lock_irqsave(&dvp_vdev->qlock, flags);
		hal_dvp_record_mode(dvp, c);
		spin_unlock_irqrestore(&dvp_vdev->qlock, flags);
	}

	dev_info(dev, "Frames to skip before stream out: %u\n", val);
	return count;
}
static DEVICE_ATTR_RW(frame_offset);

static struct attribute *aic_dvp_attr[] = {
	&dev_attr_buflist.attr,
	&dev_attr_version.attr,
	&dev_attr_stat.attr,
	&dev_attr_frame_offset.attr,
	NULL
};

static int aic_dvp_notify_bound(struct v4l2_async_notifier *notifier,
				struct v4l2_subdev *subdev,
				struct v4l2_async_connection *asd)
{
	struct aic_dvp *dvp = container_of(notifier, struct aic_dvp, notifier);

	dvp->sensor_subdev = subdev;
	dvp->sensor_pad = media_entity_get_fwnode_pad(&subdev->entity,
						   subdev->fwnode,
						   MEDIA_PAD_FL_SOURCE);
	if (dvp->sensor_pad < 0) {
		dev_err(dvp->dev, "Couldn't find output pad for subdev %s\n",
			subdev->name);
		return dvp->sensor_pad;
	}

	dev_dbg(dvp->dev, "Bound %s pad: %d\n", subdev->name, dvp->sensor_pad);
	return 0;
}

static void aic_dvp_parse_ch_num(struct aic_dvp *dvp, struct fwnode_handle *ep)
{
	struct fwnode_handle *r_ep = NULL;
	struct device_node *r_nd = NULL;
	u32 val = 0;

	dvp->ch_num = 1;

	r_ep = fwnode_graph_get_remote_endpoint(ep);
	if (!r_ep)
		return;

	if (fwnode_property_read_u32(r_ep, "demux_ch_num", &val) == 0) {
		dvp->ch_num = val;
		goto out;
	}

	r_nd = of_graph_get_port_parent(to_of_node(r_ep));
	if (r_nd) {
		val = of_graph_get_endpoint_count(r_nd);
		if (val > 5 || val == 4) {
			dev_warn(dvp->dev, "Invalid port number: %d\n", val);
			goto out;
		}

		if (val > 1)
			dvp->ch_num = val - 1;
	}

out:
	if (r_nd)
		of_node_put(r_nd);
	if (r_ep)
		fwnode_handle_put(r_ep);
}

static int aic_dvp_notify_complete(struct v4l2_async_notifier *notifier)
{
	struct aic_dvp *dvp = container_of(notifier, struct aic_dvp,
					     notifier);
	struct v4l2_subdev *subdev = &dvp->subdev;
	struct aic_dvp_vdev *dvp_vdev = NULL;
	int ret, i;

	ret = v4l2_device_register_subdev(&dvp->v4l2, subdev);
	if (ret < 0)
		return ret;

	ret = media_device_register(&dvp->mdev);
	if (ret)
		return ret;

	ret = media_create_pad_link(&dvp->sensor_subdev->entity, dvp->sensor_pad,
				    &subdev->entity, DVP_SUBDEV_SINK,
				    MEDIA_LNK_FL_ENABLED |
				    MEDIA_LNK_FL_IMMUTABLE);
	if (ret)
		goto err_clean_media;

	for (i = 0; i < dvp->ch_num; i++) {
		dvp_vdev = devm_kzalloc(dvp->dev, sizeof(struct aic_dvp_vdev), GFP_KERNEL);
		if (!dvp_vdev)
			return -ENOMEM;

		dvp_vdev->ch  = i;
		dvp_vdev->dvp = dvp;
		dvp->dvp_vdev[i] = dvp_vdev;
		ret = aic_dvp_video_register(dvp, i);
		if (ret < 0)
			return ret;

		dvp_vdev->vdev_pad.flags = MEDIA_PAD_FL_SINK | MEDIA_PAD_FL_MUST_CONNECT;
		ret = media_entity_pads_init(&dvp_vdev->vdev.entity, 1, &dvp_vdev->vdev_pad);
		if (ret < 0)
			return ret;

		/* Create link from subdev to video device */
		ret = media_create_pad_link(&subdev->entity, DVP_SUBDEV_SOURCE1 + i,
					    &dvp_vdev->vdev.entity, 0,
					    MEDIA_LNK_FL_ENABLED |
					    MEDIA_LNK_FL_IMMUTABLE);
		if (ret)
			goto err_clean_media;


		ret = aic_dvp_buf_register(dvp, i);
		if (ret)
			goto err_clean_media;
	}

	ret = v4l2_device_register_subdev_nodes(&dvp->v4l2);
	if (ret < 0)
		goto err_clean_media;

	return 0;

err_clean_media:
	media_device_unregister(&dvp->mdev);

	return ret;
}

static const struct v4l2_async_notifier_operations aic_dvp_notify_ops = {
	.bound		= aic_dvp_notify_bound,
	.complete	= aic_dvp_notify_complete,
};

static int aic_dvp_bustype2input(struct device *dev, int bustype, int buswidth)
{
	if (bustype == V4L2_MBUS_PARALLEL)
		return DVP_IN_YUV422;
	if (bustype == V4L2_MBUS_BT656) {
		if (buswidth == 16) {
			dev_info(dev, "Input is BT1120 16bit\n");
			return DVP_IN_BT1120_16;
		}
		dev_info(dev, "Input is BT656\n");
		return DVP_IN_BT656;
	}

	dev_warn(dev, "Invalid bustype %d\n", bustype);
	return DVP_IN_YUV422;
}

static int aic_dvp_notifier_init(struct aic_dvp *dvp)
{
	struct v4l2_fwnode_endpoint vep = {
		.bus_type = V4L2_MBUS_UNKNOWN,
	};
	struct v4l2_async_connection *asd;
	struct fwnode_handle *ep = NULL;
	u32 val = 0;
	int ret;

	v4l2_async_nf_init(&dvp->notifier, &dvp->v4l2);

	ep = fwnode_graph_get_endpoint_by_id(dev_fwnode(dvp->dev), 0, 0,
					     FWNODE_GRAPH_ENDPOINT_NEXT);
	if (!ep)
		return -EINVAL;

	ret = v4l2_fwnode_endpoint_parse(ep, &vep);
	if (ret)
		goto out;

	dvp->cfg.field_active = 1;
	fwnode_property_read_u32(ep, "aic,field-active", &dvp->cfg.field_active);
	if (fwnode_property_read_bool(ep, "aic,interlaced")) {
		dvp->cfg.field = V4L2_FIELD_INTERLACED;
		dev_info(dvp->dev, "Enable interlace mode\n");
	}
	if (fwnode_property_read_bool(ep, "aic,ddr-mode")) {
		dvp->cfg.ddr_mode = true;
		dev_info(dvp->dev, "Enable DDR mode\n");
	}

	dvp->bus = vep.bus.parallel;

	if (!fwnode_property_read_u32(ep, "vsync-active", &val)) {
		dvp->bus.flags &= ~(V4L2_MBUS_VSYNC_ACTIVE_HIGH |
				    V4L2_MBUS_VSYNC_ACTIVE_LOW);
		dvp->bus.flags |= val ? V4L2_MBUS_VSYNC_ACTIVE_HIGH :
					V4L2_MBUS_VSYNC_ACTIVE_LOW;
	}
	if (!fwnode_property_read_u32(ep, "hsync-active", &val)) {
		dvp->bus.flags &= ~(V4L2_MBUS_HSYNC_ACTIVE_HIGH |
				    V4L2_MBUS_HSYNC_ACTIVE_LOW);
		dvp->bus.flags |= val ? V4L2_MBUS_HSYNC_ACTIVE_HIGH :
					V4L2_MBUS_HSYNC_ACTIVE_LOW;
	}

	dvp->cfg.input = aic_dvp_bustype2input(dvp->dev, vep.bus_type,
					       dvp->bus.bus_width);

	asd = v4l2_async_nf_add_fwnode_remote(&dvp->notifier,
					      ep, struct v4l2_async_connection);
	if (IS_ERR(asd)) {
		ret = PTR_ERR(asd);
		goto out;
	}

	aic_dvp_parse_ch_num(dvp, ep);
	dev_info(dvp->dev, "Demux channel number: %d\n", dvp->ch_num);

	dvp->notifier.ops = &aic_dvp_notify_ops;
out:
	fwnode_handle_put(ep);
	return ret;
}

static void aic_dvp_check_lvds_connection(struct aic_dvp *dvp)
{
	struct device_node *ep_node = NULL;
	struct device_node *remote_ep_node = NULL;

	if (!dvp || !dvp->dev || !dvp->dev->of_node) {
		return;
	}

	ep_node = of_graph_get_next_endpoint(dvp->dev->of_node, NULL);
	if (!ep_node)
		return;

	remote_ep_node = of_graph_get_remote_endpoint(ep_node);
	if (!remote_ep_node) {
		of_node_put(ep_node);
		return;
	}

	if (!strncmp(remote_ep_node->name, "lvds_rx0_in", strlen("lvds_rx0_in")) ||
	    !strncmp(remote_ep_node->name, "lvds_rx1_in", strlen("lvds_rx1_in"))) {
		dvp->is_lvds_input = true;
		dev_info(dvp->dev, "LVDS input\n");
	}

	of_node_put(remote_ep_node);
	of_node_put(ep_node);
}

static int aic_dvp_parse_dt(struct platform_device *pdev)
{
	int ret;
	struct device *dev = &pdev->dev;
	struct aic_dvp *dvp = platform_get_drvdata(pdev);

	dvp->regs = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(dvp->regs))
		return PTR_ERR(dvp->regs);

	dvp->irq = platform_get_irq(pdev, 0);
	if (dvp->irq < 0)
		return dvp->irq;

	dvp->clk = devm_clk_get(dev, NULL);
	if (IS_ERR(dvp->clk)) {
		dev_err(dev, "Couldn't get DVP clock\n");
		return PTR_ERR(dvp->clk);
	}

	ret = of_property_read_u32(dev->of_node, "clock-rate", &dvp->clk_rate);
	if (ret) {
		dev_err(dev, "Can't parse clock-rate\n");
		return ret;
	}

	dvp->rst = devm_reset_control_get(dev, NULL);
	if (IS_ERR(dvp->rst)) {
		dev_err(dev, "Couldn't get DVP reset\n");
		return PTR_ERR(dvp->rst);
	}

	return 0;
}

static int aic_dvp_sysfs_create(struct device *dev)
{
	int i, j;

	for (i = 0; i < ARRAY_SIZE(aic_dvp_attr); i++) {
		if (!aic_dvp_attr[i])
			break;

		if (sysfs_add_file_to_group(&dev->kobj, aic_dvp_attr[i], NULL)
			< 0) {
			dev_err(dev, "Failed to create %s.\n",
				aic_dvp_attr[i]->name);
			for (j = i - 1; j >= 0; j--)
				sysfs_remove_file_from_group(&dev->kobj,
					aic_dvp_attr[j], NULL);
			return -1;
		}
	}

	return 0;
}

static int aic_dvp_probe(struct platform_device *pdev)
{
	struct v4l2_subdev *subdev;
	struct aic_dvp *dvp;
	int ret;

	dvp = devm_kzalloc(&pdev->dev, sizeof(*dvp), GFP_KERNEL);
	if (!dvp)
		return -ENOMEM;

	dvp->frame_offset = DVP_FRAME_OFFSET;
	platform_set_drvdata(pdev, dvp);
	ret = aic_dvp_parse_dt(pdev);
	if (ret < 0)
		return ret;

	dvp->dev = &pdev->dev;
	subdev = &dvp->subdev;

	aic_dvp_check_lvds_connection(dvp);

	dvp->mdev.dev = dvp->dev;
	strscpy(dvp->mdev.model, "ArtInChip DVP", sizeof(dvp->mdev.model));
	dvp->mdev.hw_revision = 1;
	media_device_init(&dvp->mdev);
	dvp->v4l2.mdev = &dvp->mdev;

	ret = v4l2_device_register(dvp->dev, &dvp->v4l2);
	if (ret) {
		dev_err(dvp->dev, "Couldn't register the v4l2 device\n");
		goto err_clean_pad;
	}

	ret = devm_request_irq(dvp->dev, dvp->irq, aic_dvp_isr, 0,
			       dev_name(dvp->dev), dvp);
	if (ret) {
		dev_err(dvp->dev, "Couldn't register our interrupt\n");
		goto err_unregister_device;
	}

	ret = aic_dvp_notifier_init(dvp);
	if (ret)
		goto err_nf_cleanup;

	/* Initialize subdev */
	v4l2_subdev_init(subdev, &aic_dvp_subdev_ops);
	subdev->flags = V4L2_SUBDEV_FL_HAS_DEVNODE | V4L2_SUBDEV_FL_HAS_EVENTS;
	subdev->entity.function = MEDIA_ENT_F_VID_IF_BRIDGE;
	subdev->entity.ops = &aic_dvp_video_entity_ops;
	subdev->owner = THIS_MODULE;
	snprintf(subdev->name, sizeof(subdev->name), AIC_DVP_NAME "-sd");
	v4l2_set_subdevdata(subdev, dvp);

	dvp->subdev_pads[DVP_SUBDEV_SINK].flags =
		MEDIA_PAD_FL_SINK | MEDIA_PAD_FL_MUST_CONNECT;
	for (int i = 0; i < dvp->ch_num; i++)
		dvp->subdev_pads[DVP_SUBDEV_SOURCE1 + i].flags = MEDIA_PAD_FL_SOURCE;

	ret = media_entity_pads_init(&subdev->entity, dvp->ch_num + 1,
				     dvp->subdev_pads);
	if (ret < 0)
		goto err_nf_cleanup;

	ret = v4l2_async_nf_register(&dvp->notifier);
	if (ret) {
		dev_err(dvp->dev, "Couldn't register our notifier.\n");
		goto err_nf_cleanup;
	}

	if (aic_dvp_sysfs_create(&pdev->dev) < 0)
		goto err_nf_unregister;

	mutex_init(&dvp->lock);
	pm_runtime_enable(&pdev->dev);
	dev_info(&pdev->dev, "ArtInChip DVP Loaded.\n");
	return 0;

err_nf_unregister:
	v4l2_async_nf_unregister(&dvp->notifier);
err_nf_cleanup:
	v4l2_async_nf_cleanup(&dvp->notifier);
err_unregister_device:
	v4l2_device_unregister(&dvp->v4l2);

err_clean_pad:
	media_device_cleanup(&dvp->mdev);

	return ret;
}

static int aic_dvp_remove(struct platform_device *pdev)
{
	struct aic_dvp *dvp = platform_get_drvdata(pdev);

	v4l2_async_nf_unregister(&dvp->notifier);
	v4l2_async_nf_cleanup(&dvp->notifier);

	for (int i = 0; i < dvp->ch_num; i++) {
		if (!dvp->dvp_vdev[i])
			continue;

		aic_dvp_buf_unregister(dvp, i);
		video_unregister_device(&dvp->dvp_vdev[i]->vdev);
	}

	media_device_unregister(&dvp->mdev);
	v4l2_device_unregister(&dvp->v4l2);
	media_device_cleanup(&dvp->mdev);
	mutex_destroy(&dvp->lock);
	return 0;
}

static const struct of_device_id aic_dvp_of_match[] = {
	{ .compatible = "artinchip,aic-dvp-v2.0" },
	{ .compatible = "artinchip,aic-dvp-v2.1" },
	{ /* Sentinel */ }
};
MODULE_DEVICE_TABLE(of, aic_dvp_of_match);

#ifdef CONFIG_PM

static int aic_dvp_pm_suspend(struct device *dev)
{
	struct aic_dvp *dvp = dev_get_drvdata(dev);

	for (int i = 0; i < dvp->ch_num; i++) {
		if (dvp->dvp_vdev[i] && dvp->dvp_vdev[i]->streaming) {
			dev_err(dvp->dev, "DVP ch%d is busy, failed to do suspend\n", i);
			return -1;
		}
	}

	if (dvp->ref_cnt) {
		aic_dvp_enable(dvp, 0);
		reset_control_assert(dvp->rst);
		clk_disable_unprepare(dvp->clk);
	}
	return 0;
}

static int aic_dvp_pm_resume(struct device *dev)
{
	struct aic_dvp *dvp = dev_get_drvdata(dev);

	if (dvp->ref_cnt) {
		clk_set_rate(dvp->clk, dvp->clk_rate);
		clk_prepare_enable(dvp->clk);
		reset_control_deassert(dvp->rst);
		aic_dvp_enable(dvp, 1);
	}
	return 0;
}

static SIMPLE_DEV_PM_OPS(aic_dvp_pm_ops,
			 aic_dvp_pm_suspend, aic_dvp_pm_resume);
#endif

static struct platform_driver aic_dvp_driver = {
	.probe	= aic_dvp_probe,
	.remove	= aic_dvp_remove,
	.driver	= {
		.name		= AIC_DVP_NAME,
		.of_match_table	= aic_dvp_of_match,
#ifdef CONFIG_PM
		.pm		= &aic_dvp_pm_ops,
#endif
	},
};
module_platform_driver(aic_dvp_driver);

MODULE_DESCRIPTION("ArtInChip DVP driver");
MODULE_AUTHOR("Matteo <duanmt@artinchip.com>");
MODULE_LICENSE("GPL");
