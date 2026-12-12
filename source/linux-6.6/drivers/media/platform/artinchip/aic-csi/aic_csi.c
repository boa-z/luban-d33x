// SPDX-License-Identifier: GPL-2.0-only
/*
 * The main part of ArtInChip CSI controller driver.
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

#include "aic_csi.h"

static const struct media_entity_operations aic_csi_video_entity_ops = {
	.link_validate = v4l2_subdev_link_validate,
};

static ssize_t buflist_show(struct device *dev,
			    struct device_attribute *devattr, char *buf)
{
	const char *str[] = {"Dequeued", "In_request", "Preparing", "Queued",
			"Active", "Done", "Error"};
	struct aic_csi *csi = dev_get_drvdata(dev);
	struct aic_csi_vdev *csi_vdev = NULL;
	struct vb2_buffer *vb;
	int i, c, len = 0;

	len = sysfs_emit(buf, "In csi->buf_list, the current buf in list:\n");
	for (c = 0; c < csi->ch_num; c++) {
		len += sysfs_emit_at(buf, len, "In CSI ch%d buf_list, the current buf:\n", c);
		csi_vdev = csi->csi_vdev[c];
		for (i = 0; i < CSI_MAX_BUF; i++) {
			if (!csi_vdev->vbuf[i]) {
				len += sysfs_emit_at(buf, len, "[%d]: Empty\n", i);
				continue;
			}

			len += sysfs_emit_at(buf, len, "[%d]: index %d, sequence %d\n",
				i, csi_vdev->vbuf[i]->vb2_buf.index,
				csi_vdev->vbuf[i]->sequence);
		}

		len += sysfs_emit_at(buf, len, "\nIn V4L2 Q-buf list:\n");
		if (list_empty(&csi_vdev->queue.queued_list)) {
			len += sysfs_emit_at(buf, len, "Empty\n");
		} else {
			list_for_each_entry(vb, &csi_vdev->queue.queued_list, queued_entry)
				len += sysfs_emit_at(buf, len, "[%d], State: %s\n",
					vb->index, str[vb->state]);
		}

		len += sysfs_emit_at(buf, len, "\nIn V4L2 DQ-buf list:\n");
		if (list_empty(&csi_vdev->queue.done_list)) {
			len += sysfs_emit_at(buf, len, "Empty\n");
		} else {
			list_for_each_entry(vb, &csi_vdev->queue.done_list, done_entry)
				len += sysfs_emit_at(buf, len, "[%d], State: %s\n",
					vb->index, str[vb->state]);
		}
	}

	return len;
}
static DEVICE_ATTR_RO(buflist);

static ssize_t stat_show(struct device *dev,
			 struct device_attribute *devattr,
			 char *buf)
{
	struct aic_csi *csi = dev_get_drvdata(dev);
	struct aic_csi_vdev *csi_vdev = NULL;
	struct aic_csi_stat *cur;
	int c, len = 0;

	for (c = 0; c < csi->ch_num; c++) {
		csi_vdev = csi->csi_vdev[c];
		if (!csi_vdev)
			continue;

		cur = &csi_vdev->stat;
		len += scnprintf(buf + len, PAGE_SIZE - len,
			"[CSI%d]: Dn %d, Up %d/%d, Dp %d, Nob %d\n",
			c, cur->done, cur->sequence, cur->update,
			cur->drop, cur->no_buf);
		len += scnprintf(buf + len, PAGE_SIZE - len,
			"\tFe %d, Pf %d, Pe %d, Ie %d, Ifo %d, Ifu %d, Wto %d\n",
			cur->frame_err, cur->pkt_fatal, cur->pkt_err,
			cur->ipi_err, cur->ipi_fifo_of, cur->ipi_fifo_uf,
			cur->wb_timeout);
	}

	return len;
}
static DEVICE_ATTR_RO(stat);

static struct attribute *aic_csi_attr[] = {
	&dev_attr_buflist.attr,
	&dev_attr_stat.attr,
	NULL
};

static int aic_csi_get_blank(struct v4l2_subdev *subdev, u32 type, u32 *val)
{
	struct v4l2_ctrl *ctrl = NULL;

	ctrl = v4l2_ctrl_find(subdev->ctrl_handler, type);
	if (!ctrl) {
		dev_err(subdev->dev, "Cannot find sensor parameter: %#x\n", type);
		return -1;
	}

	*val = v4l2_ctrl_g_ctrl(ctrl);
	return 0;
}

static bool aic_csi_need_blank(struct v4l2_subdev *sensor)
{
	if (strncmp(sensor->name, "imx307", 6) == 0)
		return true;
	else
		return false;
}

static int aic_csi_notify_bound(struct v4l2_async_notifier *notifier,
				struct v4l2_subdev *subdev,
				struct v4l2_async_connection *asd)
{
	struct aic_csi *csi = container_of(notifier, struct aic_csi,
					     notifier);

	csi->src_subdev = subdev;
	csi->src_pad = media_entity_get_fwnode_pad(&subdev->entity,
						   subdev->fwnode,
						   MEDIA_PAD_FL_SOURCE);
	if (csi->src_pad < 0) {
		dev_err(csi->dev, "Couldn't find output pad for subdev %s\n",
			subdev->name);
		return csi->src_pad;
	}
	dev_dbg(csi->dev, "Bound %s pad: %d\n", subdev->name, csi->src_pad);

	if (aic_csi_need_blank(csi->src_subdev)) {
		aic_csi_get_blank(csi->src_subdev, V4L2_CID_HBLANK, &csi->cfg.hmargin);
		aic_csi_get_blank(csi->src_subdev, V4L2_CID_VBLANK, &csi->cfg.vmargin);
	}
	return 0;
}

static void aic_csi_parse_ch_num(struct aic_csi *csi, struct fwnode_handle *ep)
{
	struct fwnode_handle *r_ep = NULL;
	struct device_node *r_nd = NULL;
	u32 val = 0;

	csi->ch_num = 1;

	r_ep = fwnode_graph_get_remote_endpoint(ep);
	if (!r_ep)
		return;

	r_nd = of_graph_get_port_parent(to_of_node(r_ep));
	if (r_nd) {
		val = of_graph_get_endpoint_count(r_nd);
		if (val > CSI_MAX_CH_NUM) {
			dev_warn(csi->dev, "Invalid port number: %d\n", val);
			goto out;
		}

		csi->ch_num = val;
	}
out:
	if (r_nd)
		of_node_put(r_nd);
	fwnode_handle_put(r_ep);
}

static int aic_csi_notify_complete(struct v4l2_async_notifier *notifier)
{
	struct aic_csi *csi = container_of(notifier, struct aic_csi, notifier);
	struct v4l2_subdev *subdev = &csi->subdev;
	struct aic_csi_vdev *csi_vdev = NULL;
	int ret, i;

	ret = v4l2_device_register_subdev(&csi->v4l2, subdev);
	if (ret < 0)
		return ret;

	ret = media_device_register(&csi->mdev);
	if (ret)
		return ret;

	for (i = 0; i < csi->ch_num; i++) {
		csi_vdev = devm_kzalloc(csi->dev, sizeof(struct aic_csi_vdev), GFP_KERNEL);
		if (!csi_vdev)
			return -ENOMEM;

		csi_vdev->ch  = i;
		csi_vdev->csi = csi;
		csi->csi_vdev[i] = csi_vdev;
		ret = aic_csi_video_register(csi, i);
		if (ret < 0)
			return ret;

		csi_vdev->vdev_pad.flags = MEDIA_PAD_FL_SINK | MEDIA_PAD_FL_MUST_CONNECT;
		ret = media_entity_pads_init(&csi_vdev->vdev.entity, 1, &csi_vdev->vdev_pad);
		if (ret < 0)
			return ret;

		/* Create link from subdev to main device */
		ret = media_create_pad_link(&subdev->entity, CSI_SUBDEV_SOURCE,
					    &csi_vdev->vdev.entity, 0,
					    MEDIA_LNK_FL_ENABLED |
					    MEDIA_LNK_FL_IMMUTABLE);
		if (ret)
			goto err_clean_media;

		ret = media_create_pad_link(&csi->src_subdev->entity, csi->src_pad,
					    &subdev->entity, CSI_SUBDEV_SINK,
					    MEDIA_LNK_FL_ENABLED |
					    MEDIA_LNK_FL_IMMUTABLE);
		if (ret)
			goto err_clean_media;

		ret = aic_csi_buf_register(csi, i);
		if (ret)
			goto err_clean_media;
	}

	ret = v4l2_device_register_subdev_nodes(&csi->v4l2);
	if (ret < 0)
		goto err_clean_media;

	return 0;

err_clean_media:
	media_device_unregister(&csi->mdev);

	return ret;
}

static const struct v4l2_async_notifier_operations aic_csi_notify_ops = {
	.bound		= aic_csi_notify_bound,
	.complete	= aic_csi_notify_complete,
};

static int aic_csi_notifier_init(struct aic_csi *csi)
{
	struct v4l2_fwnode_endpoint vep = {
		.bus_type = V4L2_MBUS_CSI2_DPHY,
	};
	struct v4l2_async_connection *asd;
	struct fwnode_handle *handle = NULL, *r_handle = NULL;
	int ret = 0;

	v4l2_async_nf_init(&csi->notifier, &csi->v4l2);

	handle = fwnode_graph_get_endpoint_by_id(dev_fwnode(csi->dev), 0, 0,
						 FWNODE_GRAPH_ENDPOINT_NEXT);
	if (!handle)
		return -EINVAL;

	r_handle = fwnode_graph_get_remote_endpoint(handle);
	if (!r_handle) {
		dev_err(csi->dev, "Failed to get remote endpoint\n");
		goto out;
	}

	ret = v4l2_fwnode_endpoint_parse(r_handle, &vep);
	if (ret)
		goto out;

	csi->cfg.data_lanes = vep.bus.mipi_csi2.num_data_lanes;
	if (!csi->cfg.data_lanes ||
	    csi->cfg.data_lanes > CSI_N_LANES_LANES_MAX) {
		dev_err(csi->dev, "Invalid data lanes number: %d\n", csi->cfg.data_lanes);
		ret = -EINVAL;
		goto out;
	}

	asd = v4l2_async_nf_add_fwnode_remote(&csi->notifier, handle,
					      struct v4l2_async_connection);
	if (IS_ERR(asd)) {
		ret = PTR_ERR(asd);
		goto out;
	}

	aic_csi_parse_ch_num(csi, handle);
	dev_info(csi->dev, "CSI Channel number: %d, data lanes: %d\n",
		 csi->ch_num, csi->cfg.data_lanes);

	csi->notifier.ops = &aic_csi_notify_ops;
out:
	if (r_handle)
		fwnode_handle_put(r_handle);
	if (handle)
		fwnode_handle_put(handle);
	return ret;
}

static int aic_csi_parse_dt(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct aic_csi *csi = platform_get_drvdata(pdev);

	csi->regs = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(csi->regs))
		return PTR_ERR(csi->regs);

	csi->irq = platform_get_irq(pdev, 0);
	if (csi->irq < 0)
		return csi->irq;

	csi->clk = devm_clk_get(dev, NULL);
	if (IS_ERR(csi->clk)) {
		dev_err(dev, "Couldn't get CSI clock\n");
		return PTR_ERR(csi->clk);
	}

	csi->rst = devm_reset_control_get(dev, NULL);
	if (IS_ERR(csi->rst)) {
		dev_err(dev, "Couldn't get CSI reset\n");
		return PTR_ERR(csi->rst);
	}

	csi->dphy = devm_phy_get(dev, NULL);
	if (IS_ERR(csi->dphy)) {
		dev_err(dev, "Couldn't get the MIPI D-PHY\n");
		return PTR_ERR(csi->dphy);
	}

	/* SYSCFG regmap to select the D-PHY owner, optional for old SoCs */
	csi->syscfg = syscon_regmap_lookup_by_phandle(dev->of_node, "aic,syscfg");
	if (IS_ERR(csi->syscfg)) {
		dev_dbg(dev, "No aic,syscfg property, skip D-PHY owner select\n");
		csi->syscfg = NULL;
	}

	return 0;
}

static int aic_csi_sysfs_create(struct device *dev)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(aic_csi_attr); i++) {
		if (!aic_csi_attr[i])
			break;

		if (sysfs_add_file_to_group(&dev->kobj, aic_csi_attr[i], NULL)
			< 0) {
			dev_err(dev, "Failed to create %s.\n",
				aic_csi_attr[i]->name);
			return -1;
		}
	}

	return 0;
}

static int aic_csi_check_chip_ver(struct device *dev)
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

	dev_dbg(dev, "CSI: Chip version %#x-%#x\n", wafer, ver);
	return 0;
}

static int aic_csi_probe(struct platform_device *pdev)
{
	struct v4l2_subdev *subdev;
	struct aic_csi *csi;
	int ret;

	csi = devm_kzalloc(&pdev->dev, sizeof(*csi), GFP_KERNEL);
	if (!csi)
		return -ENOMEM;

	platform_set_drvdata(pdev, csi);
	ret = aic_csi_parse_dt(pdev);
	if (ret < 0)
		return ret;

	ret = aic_csi_check_chip_ver(&pdev->dev);
	if (ret < 0)
		return ret;

	csi->dev = &pdev->dev;
	subdev = &csi->subdev;

	csi->mdev.dev = csi->dev;
	strscpy(csi->mdev.model, "ArtInChip CSI", sizeof(csi->mdev.model));
	csi->mdev.hw_revision = 1;
	media_device_init(&csi->mdev);
	csi->v4l2.mdev = &csi->mdev;

	/* Initialize subdev */
	v4l2_subdev_init(subdev, &aic_csi_subdev_ops);
	subdev->flags = V4L2_SUBDEV_FL_HAS_DEVNODE | V4L2_SUBDEV_FL_HAS_EVENTS;
	subdev->entity.function = MEDIA_ENT_F_VID_IF_BRIDGE;
	subdev->entity.ops = &aic_csi_video_entity_ops;
	subdev->owner = THIS_MODULE;
	snprintf(subdev->name, sizeof(subdev->name), AIC_CSI_NAME "-sd");
	v4l2_set_subdevdata(subdev, csi);

	csi->subdev_pads[CSI_SUBDEV_SINK].flags =
		MEDIA_PAD_FL_SINK | MEDIA_PAD_FL_MUST_CONNECT;
	csi->subdev_pads[CSI_SUBDEV_SOURCE].flags = MEDIA_PAD_FL_SOURCE;
	ret = media_entity_pads_init(&subdev->entity, CSI_SUBDEV_PAD_NUM,
				     csi->subdev_pads);
	if (ret < 0)
		return ret;

	ret = v4l2_device_register(csi->dev, &csi->v4l2);
	if (ret) {
		dev_err(csi->dev, "Couldn't register the v4l2 device\n");
		goto err_clean_pad;
	}

	ret = devm_request_irq(csi->dev, csi->irq, aic_csi_isr, 0,
			       dev_name(csi->dev), csi);
	if (ret) {
		dev_err(csi->dev, "Couldn't register our interrupt\n");
		goto err_unregister_device;
	}

	ret = aic_csi_notifier_init(csi);
	if (ret)
		goto err_unregister_device;

	ret = v4l2_async_nf_register(&csi->notifier);
	if (ret) {
		dev_err(csi->dev, "Couldn't register our notifier.\n");
		goto err_unregister_device;
	}

	if (aic_csi_sysfs_create(&pdev->dev) < 0)
		goto err_unregister_device;

	pm_runtime_enable(&pdev->dev);
	dev_info(&pdev->dev, "ArtInChip CSI Loaded.\n");
	return 0;

err_unregister_device:
	v4l2_device_unregister(&csi->v4l2);

err_clean_pad:
	media_device_cleanup(&csi->mdev);

	return ret;
}

static int aic_csi_remove(struct platform_device *pdev)
{
	struct aic_csi *csi = platform_get_drvdata(pdev);

	v4l2_async_nf_unregister(&csi->notifier);
	v4l2_async_nf_cleanup(&csi->notifier);

	for (int i = 0; i < csi->ch_num; i++) {
		if (!csi->csi_vdev[i])
			continue;

		aic_csi_buf_unregister(csi, i);
		video_unregister_device(&csi->csi_vdev[i]->vdev);
	}

	media_device_unregister(&csi->mdev);
	v4l2_device_unregister(&csi->v4l2);
	media_device_cleanup(&csi->mdev);
	return 0;
}

static const struct of_device_id aic_csi_of_match[] = {
	{ .compatible = "artinchip,aic-csi-v1.0" },
	{ .compatible = "artinchip,aic-csi-v1.1" },
	{ .compatible = "artinchip,aic-csi-v2.0" },
	{ /* Sentinel */ }
};
MODULE_DEVICE_TABLE(of, aic_csi_of_match);

#ifdef CONFIG_PM

static int aic_csi_pm_suspend(struct device *dev)
{
	struct aic_csi *csi = dev_get_drvdata(dev);

	for (int i = 0; i < csi->ch_num; i++) {
		if (csi->csi_vdev[i] && READ_ONCE(csi->csi_vdev[i]->streaming)) {
			dev_err(csi->dev, "CSI ch%d is busy, failed to do suspend\n", i);
			return -1;
		}
	}

	if (csi->ref_cnt) {
		aic_csi_enable(csi, false);
		phy_exit(csi->dphy);
		reset_control_assert(csi->rst);
		clk_disable_unprepare(csi->clk);
	}
	return 0;
}

static int aic_csi_pm_resume(struct device *dev)
{
	struct aic_csi *csi = dev_get_drvdata(dev);

	if (csi->ref_cnt) {
		clk_prepare_enable(csi->clk);
		reset_control_deassert(csi->rst);
		phy_init(csi->dphy);
		aic_csi_enable(csi, true);
	}
	return 0;
}

static SIMPLE_DEV_PM_OPS(aic_csi_pm_ops,
			 aic_csi_pm_suspend, aic_csi_pm_resume);
#endif

static struct platform_driver aic_csi_driver = {
	.probe	= aic_csi_probe,
	.remove	= aic_csi_remove,
	.driver	= {
		.name		= AIC_CSI_NAME,
		.of_match_table	= aic_csi_of_match,
#ifdef CONFIG_PM
		.pm		= &aic_csi_pm_ops,
#endif
	},
};
module_platform_driver(aic_csi_driver);

MODULE_DESCRIPTION("ArtInChip CSI driver");
MODULE_AUTHOR("Matteo <duanmt@artinchip.com>");
MODULE_LICENSE("GPL");
