
// SPDX-License-Identifier: GPL-2.0-only
/*
 * The main part of ArtInChip DSI Rx controller driver.
 *
 * Copyright (C) 2020-2025 ArtInChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#include <linux/clk.h>
#include <linux/clk-provider.h>
#include <linux/interrupt.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/nvmem-consumer.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/of_graph.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>
#include <linux/regmap.h>
#include <linux/reset.h>
#include <linux/videodev2.h>

#include <media/v4l2-dev.h>
#include <media/v4l2-device.h>
#include <media/v4l2-fwnode.h>
#include <media/v4l2-ioctl.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-mediabus.h>

#include <media/videobuf2-core.h>
#include <media/videobuf2-dma-contig.h>

#include "aic_dsi_rx.h"

static const struct media_entity_operations aic_dsi_video_entity_ops = {
	.link_validate = v4l2_subdev_link_validate,
};

static ssize_t buflist_show(struct device *dev,
			    struct device_attribute *devattr, char *buf)
{
	const char *str[] = {"Dequeued", "In_request", "Preparing", "Queued",
			"Active", "Done", "Error"};
	struct aic_dsi *dsi = dev_get_drvdata(dev);
	struct aic_dsi_vdev *dsi_vdev = dsi->dsi_vdev;
	struct vb2_buffer *vb;
	int i, len = 0;

	len = sysfs_emit(buf, "In dsi->buf_list, the current buf in list:\n");
	for (i = 0; i < DSI_MAX_BUF; i++) {
		if (!dsi_vdev->vbuf[i]) {
			len += sysfs_emit_at(buf, len, "[%d]: Empty\n", i);
			continue;
		}

		len += sysfs_emit_at(buf, len, "[%d]: index %d, sequence %d\n",
			i, dsi_vdev->vbuf[i]->vb2_buf.index,
			dsi_vdev->vbuf[i]->sequence);
	}

	len += sysfs_emit_at(buf, len, "\nIn V4L2 Q-buf list:\n");
	if (list_empty(&dsi_vdev->queue.queued_list)) {
		len += sysfs_emit_at(buf, len, "Empty\n");
	} else {
		list_for_each_entry(vb, &dsi_vdev->queue.queued_list, queued_entry)
			len += sysfs_emit_at(buf, len, "[%d], State: %s\n",
				vb->index, str[vb->state]);
	}

	len += sysfs_emit_at(buf, len, "\nIn V4L2 DQ-buf list:\n");
	if (list_empty(&dsi_vdev->queue.done_list)) {
		len += sysfs_emit_at(buf, len, "Empty\n");
	} else {
		list_for_each_entry(vb, &dsi_vdev->queue.done_list, done_entry)
			len += sysfs_emit_at(buf, len, "[%d], State: %s\n",
				vb->index, str[vb->state]);
	}

	return len;
}
static DEVICE_ATTR_RO(buflist);

static ssize_t stat_show(struct device *dev,
			 struct device_attribute *devattr, char *buf)
{
	struct aic_dsi *dsi = dev_get_drvdata(dev);
	struct aic_dsi_vdev *dsi_vdev = dsi->dsi_vdev;
	struct aic_dsi_stat *cur = &dsi_vdev->stat;

	return scnprintf(buf, PAGE_SIZE,
		"[DSI Rx]: Dn %d, Up %d/%d, Dp %d, Nob %d, Rx trg %d,\n"
		"  Err rpt %d, FIFO fatal %d, WB timeout %d,\n"
		"  VDI %d-%d, CDI %d-%d-%d, DSI dev %d-%d, PHY %d-%d\n"
		"  ISR %d main[%d/%d/%d/%d/%d/%d]\n",
		cur->done, cur->sequence, cur->update, cur->drop, cur->no_buf,
		cur->rx_trigger, cur->err_report, cur->fifo_fatal, cur->wb_timeout,
		cur->vdi, cur->vdi_fatal, cur->cdi, cur->cdi_fatal, cur->cdi_fifo,
		cur->dsi_dev, cur->dsi_dev_fatal, cur->phy, cur->phy_fatal,
		cur->irq_total,
		cur->irq_main[0], cur->irq_main[1], cur->irq_main[2],
		cur->irq_main[3], cur->irq_main[4], cur->irq_main[5]);
}
static DEVICE_ATTR_RO(stat);

static struct attribute *aic_dsi_attr[] = {
	&dev_attr_buflist.attr,
	&dev_attr_stat.attr,
	NULL
};

static int aic_dsi_parse_dt(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct aic_dsi *dsi = platform_get_drvdata(pdev);
	int lanes;

	dsi->regs = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(dsi->regs))
		return PTR_ERR(dsi->regs);

	dsi->irq = platform_get_irq(pdev, 0);
	if (dsi->irq < 0)
		return dsi->irq;

	dsi->clk = devm_clk_get(dev, NULL);
	if (IS_ERR(dsi->clk)) {
		dev_err(dev, "Couldn't get DSI clock\n");
		return PTR_ERR(dsi->clk);
	}

	dsi->rst = devm_reset_control_get(dev, NULL);
	if (IS_ERR(dsi->rst)) {
		dev_err(dev, "Couldn't get DSI reset\n");
		return PTR_ERR(dsi->rst);
	}

	dsi->dphy = devm_phy_get(dev, NULL);
	if (IS_ERR(dsi->dphy)) {
		dev_err(dev, "Couldn't get the MIPI D-PHY\n");
		return PTR_ERR(dsi->dphy);
	}

	/* SYSCFG regmap to select the D-PHY owner, optional for old SoCs */
	dsi->syscfg = syscon_regmap_lookup_by_phandle(dev->of_node, "aic,syscfg");
	if (IS_ERR(dsi->syscfg)) {
		dev_dbg(dev, "No aic,syscfg property, skip D-PHY owner select\n");
		dsi->syscfg = NULL;
	}

	/*
	 * Input timing/format. There is no in-SoC source subdev (the DSI
	 * input comes from an external board), so the D-PHY pixel rate,
	 * lane count and default format are described by our own DT node,
	 * exactly like the LVDS Rx controller does.
	 */
	if (of_property_read_u32(dev->of_node, "clock-frequency", &dsi->cfg.pixclk))
		dev_warn(dev, "no clock-frequency, D-PHY has no pixel rate\n");

	lanes = of_property_count_u32_elems(dev->of_node, "data-lanes");
	if (lanes <= 0 || lanes > DSI_MAX_LANE_NUM) {
		dev_err(dev, "Invalid data lanes number: %d\n", lanes);
		return -EINVAL;
	}
	dsi->cfg.data_lanes = lanes;

	of_property_read_u32(dev->of_node, "hactive", &dsi->cfg.def_width);
	of_property_read_u32(dev->of_node, "vactive", &dsi->cfg.def_height);
	of_property_read_u32(dev->of_node, "interface-format", &dsi->cfg.def_mbus_code);

	dsi->cfg.hs_eotp = of_property_read_bool(dev->of_node, "aic,hs-eotp");
	dsi->cfg.event_mode = !of_property_read_bool(dev->of_node, "aic,pulse-mode");
	of_property_read_u32(dev->of_node, "aic,video-vc", &dsi->cfg.video_vc);
	if (dsi->cfg.video_vc > 3) {
		dev_warn(dev, "aic,video-vc %u out of range (0-3), using VC0\n",
			 dsi->cfg.video_vc);
		dsi->cfg.video_vc = 0;
	}

	dsi->cfg.cdi_enable = of_property_read_bool(dev->of_node, "aic,cdi-enable");

	dev_info(dev, "DSI Rx: %d lanes, pixclk %u Hz, %ux%u, EoTP %d, VDI %s VC%u, CDI %d\n",
		 dsi->cfg.data_lanes, dsi->cfg.pixclk,
		 dsi->cfg.def_width, dsi->cfg.def_height, dsi->cfg.hs_eotp,
		 dsi->cfg.event_mode ? "event/burst" : "pulse", dsi->cfg.video_vc,
		 dsi->cfg.cdi_enable);

	return 0;
}

static int aic_dsi_sysfs_create(struct device *dev)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(aic_dsi_attr); i++) {
		if (!aic_dsi_attr[i])
			break;

		if (sysfs_add_file_to_group(&dev->kobj, aic_dsi_attr[i], NULL)
			< 0) {
			dev_err(dev, "Failed to create %s.\n",
				aic_dsi_attr[i]->name);
			return -1;
		}
	}

	return 0;
}

static int aic_dsi_check_chip_ver(struct device *dev)
{
	u32 wafer = 0, ver = 0;
	int ret = 0;

	ret = nvmem_cell_read_u32(dev, "wafer_id", &wafer);
	if (ret) {
		dev_info(dev, "No wafer_id nvmem cell (%d), skip version check\n", ret);
		return ret;
	}

	ret = nvmem_cell_read_u32(dev, "cp_ver", &ver);
	if (ret) {
		dev_info(dev, "No cp_ver nvmem cell (%d), skip version check\n", ret);
		return ret;
	}

	if (wafer == 0 && ver < 0x10) {
		dev_err(dev, "Unsupported version %#x-%#x\n", wafer, ver);
		return -ENODEV;
	}

	dev_dbg(dev, "DSI Rx: Chip version %#x-%#x\n", wafer, ver);
	return 0;
}

static int aic_dsi_probe(struct platform_device *pdev)
{
	struct aic_dsi_vdev *dsi_vdev;
	struct v4l2_subdev *subdev;
	struct aic_dsi *dsi;
	int ret;

	dsi = devm_kzalloc(&pdev->dev, sizeof(*dsi), GFP_KERNEL);
	if (!dsi)
		return -ENOMEM;

	platform_set_drvdata(pdev, dsi);
	dsi->dev = &pdev->dev;

	ret = aic_dsi_parse_dt(pdev);
	if (ret < 0)
		return ret;

	ret = aic_dsi_check_chip_ver(&pdev->dev);
	if (ret < 0)
		return ret;

	/* Initialize media device */
	dsi->mdev.dev = dsi->dev;
	strscpy(dsi->mdev.model, "AIC DSI Rx", sizeof(dsi->mdev.model));
	dsi->mdev.hw_revision = 1;
	media_device_init(&dsi->mdev);
	dsi->v4l2.mdev = &dsi->mdev;

	ret = v4l2_device_register(dsi->dev, &dsi->v4l2);
	if (ret) {
		dev_err(dsi->dev, "Couldn't register the v4l2 device\n");
		goto err_clean_media;
	}

	/* Initialize subdev (bridge).
	 * The sink pad has no V4L2 source subdev to bind to (the DSI input
	 * comes from an external board), so MUST_CONNECT is not set here,
	 * otherwise media_pipeline_start() fails with -ENOLINK on streamon.
	 */
	subdev = &dsi->subdev;
	v4l2_subdev_init(subdev, &aic_dsi_subdev_ops);
	subdev->flags = V4L2_SUBDEV_FL_HAS_DEVNODE | V4L2_SUBDEV_FL_HAS_EVENTS;
	subdev->entity.function = MEDIA_ENT_F_VID_IF_BRIDGE;
	subdev->entity.ops = &aic_dsi_video_entity_ops;
	subdev->owner = THIS_MODULE;
	snprintf(subdev->name, sizeof(subdev->name), AIC_DSI_NAME "-sd");
	v4l2_set_subdevdata(subdev, dsi);

	dsi->subdev_pads[DSI_SUBDEV_SINK].flags = MEDIA_PAD_FL_SINK;
	dsi->subdev_pads[DSI_SUBDEV_SOURCE].flags = MEDIA_PAD_FL_SOURCE;
	ret = media_entity_pads_init(&subdev->entity, DSI_SUBDEV_PAD_NUM,
				     dsi->subdev_pads);
	if (ret < 0)
		goto err_unregister_device;

	ret = v4l2_device_register_subdev(&dsi->v4l2, subdev);
	if (ret < 0) {
		dev_err(dsi->dev, "Couldn't register subdev\n");
		goto err_unregister_device;
	}

	/* Allocate the video device context */
	dsi_vdev = devm_kzalloc(dsi->dev, sizeof(*dsi_vdev), GFP_KERNEL);
	if (!dsi_vdev) {
		ret = -ENOMEM;
		goto err_unregister_subdev;
	}
	dsi_vdev->ch  = 0;
	dsi_vdev->dsi = dsi;
	dsi->dsi_vdev = dsi_vdev;

	ret = aic_dsi_video_register(dsi);
	if (ret < 0) {
		dev_err(dsi->dev, "Couldn't register video device\n");
		goto err_unregister_subdev;
	}

	dsi_vdev->vdev_pad.flags = MEDIA_PAD_FL_SINK | MEDIA_PAD_FL_MUST_CONNECT;
	ret = media_entity_pads_init(&dsi_vdev->vdev.entity, 1,
				     &dsi_vdev->vdev_pad);
	if (ret < 0)
		goto err_unregister_video;

	/* Create link from subdev source to the video device sink */
	ret = media_create_pad_link(&subdev->entity, DSI_SUBDEV_SOURCE,
				    &dsi_vdev->vdev.entity, 0,
				    MEDIA_LNK_FL_ENABLED |
				    MEDIA_LNK_FL_IMMUTABLE);
	if (ret)
		goto err_unregister_video;

	ret = aic_dsi_buf_register(dsi);
	if (ret)
		goto err_unregister_video;

	ret = devm_request_irq(dsi->dev, dsi->irq, aic_dsi_isr, 0,
			       dev_name(dsi->dev), dsi);
	if (ret) {
		dev_err(dsi->dev, "Couldn't register our interrupt\n");
		goto err_unregister_buf;
	}

	ret = v4l2_device_register_subdev_nodes(&dsi->v4l2);
	if (ret < 0)
		goto err_unregister_buf;

	ret = media_device_register(&dsi->mdev);
	if (ret) {
		dev_err(dsi->dev, "Couldn't register media device\n");
		goto err_unregister_buf;
	}

	if (aic_dsi_sysfs_create(&pdev->dev) < 0)
		goto err_unregister_media;

	pm_runtime_enable(&pdev->dev);
	dev_info(&pdev->dev, "ArtInChip MIPI-DSI Rx Loaded.\n");
	return 0;

err_unregister_media:
	media_device_unregister(&dsi->mdev);
err_unregister_buf:
	aic_dsi_buf_unregister(dsi);
err_unregister_video:
	video_unregister_device(&dsi_vdev->vdev);
err_unregister_subdev:
	v4l2_device_unregister_subdev(subdev);
err_unregister_device:
	v4l2_device_unregister(&dsi->v4l2);
err_clean_media:
	media_device_cleanup(&dsi->mdev);

	return ret;
}

static int aic_dsi_remove(struct platform_device *pdev)
{
	struct aic_dsi *dsi = platform_get_drvdata(pdev);

	pm_runtime_disable(&pdev->dev);

	aic_dsi_buf_unregister(dsi);
	video_unregister_device(&dsi->dsi_vdev->vdev);
	v4l2_device_unregister_subdev(&dsi->subdev);

	media_device_unregister(&dsi->mdev);
	v4l2_device_unregister(&dsi->v4l2);
	media_device_cleanup(&dsi->mdev);
	return 0;
}

static const struct of_device_id aic_dsi_of_match[] = {
	{ .compatible = "artinchip,aic-mipi-dsi-rx-v1.0" },
	{ /* Sentinel */ }
};
MODULE_DEVICE_TABLE(of, aic_dsi_of_match);

#ifdef CONFIG_PM

static int aic_dsi_pm_suspend(struct device *dev)
{
	struct aic_dsi *dsi = dev_get_drvdata(dev);

	if (dsi->dsi_vdev && READ_ONCE(dsi->dsi_vdev->streaming)) {
		dev_err(dsi->dev, "DSI is busy, failed to do suspend\n");
		return -1;
	}

	if (dsi->ref_cnt) {
		aic_dsi_enable(dsi, false);
		phy_exit(dsi->dphy);
		reset_control_assert(dsi->rst);
		clk_disable_unprepare(dsi->clk);
	}
	return 0;
}

static int aic_dsi_pm_resume(struct device *dev)
{
	struct aic_dsi *dsi = dev_get_drvdata(dev);

	if (dsi->ref_cnt) {
		clk_prepare_enable(dsi->clk);
		reset_control_deassert(dsi->rst);
		aic_dsi_wb_qos_set(dsi);
		phy_init(dsi->dphy);
		aic_dsi_enable(dsi, true);
	}
	return 0;
}

static SIMPLE_DEV_PM_OPS(aic_dsi_pm_ops,
			 aic_dsi_pm_suspend, aic_dsi_pm_resume);
#endif

static struct platform_driver aic_dsi_driver = {
	.probe	= aic_dsi_probe,
	.remove	= aic_dsi_remove,
	.driver	= {
		.name		= AIC_DSI_NAME,
		.of_match_table	= aic_dsi_of_match,
#ifdef CONFIG_PM
		.pm		= &aic_dsi_pm_ops,
#endif
	},
};
module_platform_driver(aic_dsi_driver);

MODULE_DESCRIPTION("ArtInChip DSI driver");
MODULE_AUTHOR("Matteo <duanmt@artinchip.com>");
MODULE_LICENSE("GPL");
