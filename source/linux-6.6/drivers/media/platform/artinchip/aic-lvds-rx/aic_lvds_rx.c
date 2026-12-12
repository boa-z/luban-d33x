// SPDX-License-Identifier: GPL-2.0-only
/*
 * Main driver for ArtInChip LVDS Rx controller.
 *
 * Copyright (C) 2023-2026 ArtInChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#include <linux/clk.h>
#include <linux/clk-provider.h>
#include <linux/interrupt.h>
#include <linux/kstrtox.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/phy/phy.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>
#include <linux/reset.h>
#include <linux/spinlock.h>
#include <linux/string.h>
#include <linux/sysfs.h>
#include <linux/videodev2.h>

#include <media/v4l2-dev.h>
#include <media/v4l2-device.h>
#include <media/v4l2-fwnode.h>
#include <media/v4l2-ioctl.h>
#include <media/v4l2-mediabus.h>

#include <media/videobuf2-core.h>
#include <media/videobuf2-dma-contig.h>
#include <media/videobuf2-v4l2.h>

#include "aic_lvds_rx.h"

static bool runtime_pm;
module_param(runtime_pm, bool, 0444);
MODULE_PARM_DESC(runtime_pm, "Enable runtime PM (default: 0)");

static const struct media_entity_operations aic_lvds_rx_entity_ops = {
	.link_validate = v4l2_subdev_link_validate,
};

static int aic_lvds_rx_parse_dt(struct platform_device *pdev,
				struct aic_lvds_rx *lvds)
{
	struct device *dev = &pdev->dev;
	u32 ch;
	int ret;

	lvds->regs = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(lvds->regs)) {
		dev_err(dev, "Couldn't map controller registers\n");
		return PTR_ERR(lvds->regs);
	}

	lvds->irq = platform_get_irq(pdev, 0);
	if (lvds->irq < 0)
		return lvds->irq;

	lvds->clk_wb = devm_clk_get(dev, NULL);
	if (IS_ERR(lvds->clk_wb)) {
		dev_err(dev, "Couldn't get clock\n");
		return PTR_ERR(lvds->clk_wb);
	}

	ret = of_property_read_u32(dev->of_node, "clock-rate",
				   &lvds->clk_rate);
	if (ret) {
		dev_err(dev, "Can't parse clock-rate\n");
		return ret;
	}

	lvds->rst_wb = devm_reset_control_get_exclusive(dev, NULL);
	if (IS_ERR(lvds->rst_wb)) {
		dev_err(dev, "Couldn't get reset\n");
		return PTR_ERR(lvds->rst_wb);
	}

	for (ch = 0; ch < LVDS_RX_MAX_CH; ch++)
		lvds->link[ch].lvds = lvds;

	return aic_lvds_rx_of_parse(dev, lvds);
}

static int aic_lvds_rx_phy_start(struct aic_lvds_rx *lvds, u32 ch)
{
	struct aic_lvds_rx_link *link = &lvds->link[ch];
	union phy_configure_opts opts = { 0 };
	int ret;

	if (!link->phy)
		return 0;

	/* LVDS TRX PHY: run the RX power-on sequence */
	ret = phy_init(link->phy);
	if (ret)
		return ret;

	ret = phy_set_mode_ext(link->phy, PHY_MODE_LVDS, link->mode);
	if (ret)
		goto err_phy_exit;

	/* Per-lane line clock: x7 normally. When the links carry one image
	 * split in half, each link runs at half the pixel rate, so x3.5.
	 */
	if (link->pixclk)
		opts.lvds.differential_clk_rate = (unsigned long)link->pixclk * 7 /
				(lvds->link_mode == LVDS_RX_DUAL_LINK ? 2 : 1);

	opts.lvds.polarity = link->pols;

	ret = phy_configure(link->phy, &opts);
	if (ret)
		goto err_phy_exit;

	ret = phy_power_on(link->phy);
	if (ret)
		goto err_phy_exit;

	return 0;

err_phy_exit:
	phy_exit(link->phy);
	return ret;
}

static void aic_lvds_rx_phy_stop(struct aic_lvds_rx *lvds, u32 ch)
{
	if (!lvds->link[ch].phy)
		return;

	phy_power_off(lvds->link[ch].phy);
	phy_exit(lvds->link[ch].phy);
}

/* Bring the controller up.  power_lock serialises the power transitions, so
 * two links cannot power the hardware up twice.  hw_lock guards the global
 * registers; enable_irq() runs outside it because it may wait for the
 * handler, which takes hw_lock.  power_state is only used under power_lock,
 * in process context.
 */
int aic_lvds_rx_hw_enable(struct aic_lvds_rx *lvds)
{
	unsigned long flags;
	u32 ch;
	int ret;

	mutex_lock(&lvds->power_lock);

	if (lvds->power_state != LVDS_RX_POWER_OFF) {
		mutex_unlock(&lvds->power_lock);
		return 0;
	}

	for (ch = 0; ch < LVDS_RX_MAX_CH; ch++) {
		if (!lvds->link[ch].in_use)
			continue;

		ret = aic_lvds_rx_phy_start(lvds, ch);
		if (ret)
			goto err_phy_stop;
	}

	ret = clk_set_rate(lvds->clk_wb, lvds->clk_rate);
	if (ret)
		goto err_phy_stop;

	ret = clk_prepare_enable(lvds->clk_wb);
	if (ret)
		goto err_phy_stop;

	ret = reset_control_deassert(lvds->rst_wb);
	if (ret)
		goto err_clk_disable;

	/* The global registers are also written from the interrupt handler. */
	spin_lock_irqsave(&lvds->hw_lock, flags);
	aic_lvds_rx_qos_set(lvds);
	aic_lvds_rx_enable(lvds, 1);
	spin_unlock_irqrestore(&lvds->hw_lock, flags);

	/* Publish POWER_ON under power_lock before enabling the IRQ.
	 * No interrupt handler reads power_state, so it does not need
	 * hw_lock.
	 */
	lvds->power_state = LVDS_RX_POWER_ON;

	enable_irq(lvds->irq);

	mutex_unlock(&lvds->power_lock);
	return 0;

err_clk_disable:
	clk_disable_unprepare(lvds->clk_wb);
err_phy_stop:
	/* The failing link already ran phy_exit() on its own error path */
	while (ch > 0) {
		ch--;
		if (lvds->link[ch].in_use)
			aic_lvds_rx_phy_stop(lvds, ch);
	}
	mutex_unlock(&lvds->power_lock);
	return ret;
}

/* Bring the controller down.  Callers must ensure no stream is running:
 * remove() checks link->state under qlock, and the PM callbacks return
 * -EBUSY while a link is not IDLE.  power_state is only used under
 * power_lock, in process context.
 */
static void aic_lvds_rx_hw_disable(struct aic_lvds_rx *lvds)
{
	unsigned long flags;
	u32 ch;

	mutex_lock(&lvds->power_lock);

	if (lvds->power_state == LVDS_RX_POWER_OFF) {
		mutex_unlock(&lvds->power_lock);
		return;
	}

	/* disable_irq() waits for the handler, which takes hw_lock; call it
	 * before taking that lock and before the clock goes away.  Power down
	 * even if a caller missed the stream-state check: remove must not leave
	 * the controller running.
	 */
	disable_irq(lvds->irq);

	spin_lock_irqsave(&lvds->hw_lock, flags);
	aic_lvds_rx_enable(lvds, 0);
	spin_unlock_irqrestore(&lvds->hw_lock, flags);

	lvds->power_state = LVDS_RX_POWER_OFF;

	reset_control_assert(lvds->rst_wb);
	clk_disable_unprepare(lvds->clk_wb);
	for (ch = 0; ch < LVDS_RX_MAX_CH; ch++)
		if (lvds->link[ch].in_use)
			aic_lvds_rx_phy_stop(lvds, ch);

	mutex_unlock(&lvds->power_lock);
}

static ssize_t stat_show(struct device *dev,
			 struct device_attribute *devattr,
			 char *buf)
{
	struct aic_lvds_rx *lvds = dev_get_drvdata(dev);
	int len = 0;
	u32 ch;

	for (ch = 0; ch < LVDS_RX_MAX_CH; ch++) {
		struct aic_lvds_rx_link *link = &lvds->link[ch];
		struct aic_lvds_rx_stat cur;
		unsigned long flags;

		if (!lvds_rx_owns_video(lvds, ch))
			continue;

		/* Snapshot against the ISR, which updates the same counters. */
		spin_lock_irqsave(&link->qlock, flags);
		cur = link->stat;
		spin_unlock_irqrestore(&link->qlock, flags);

		len += scnprintf(buf + len, PAGE_SIZE - len,
			"[video%u ch%u]: Dn %d, Up %d/%d, Nob %d, Fu %d, Vc %d, Hc %d, Dt %d\n",
			(unsigned int)link->vdev.num, ch, cur.done,
			cur.sequence, cur.update, cur.no_buf, cur.full,
			cur.ver_chg, cur.hor_chg, cur.drain_timeouts);
	}

	return len;
}
static DEVICE_ATTR_RO(stat);

static struct attribute *aic_lvds_rx_attr[] = {
	&dev_attr_stat.attr,
	NULL
};

static int aic_lvds_rx_sysfs_create(struct device *dev)
{
	int i, j, ret;

	for (i = 0; i < ARRAY_SIZE(aic_lvds_rx_attr); i++) {
		if (!aic_lvds_rx_attr[i])
			break;

		ret = sysfs_add_file_to_group(&dev->kobj, aic_lvds_rx_attr[i],
					      NULL);
		if (ret) {
			dev_err(dev, "Failed to create %s.\n",
				aic_lvds_rx_attr[i]->name);
			for (j = i - 1; j >= 0; j--)
				sysfs_remove_file_from_group(&dev->kobj,
					aic_lvds_rx_attr[j], NULL);
			return ret;
		}
	}

	return 0;
}

static void aic_lvds_rx_sysfs_remove(struct device *dev)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(aic_lvds_rx_attr); i++) {
		if (!aic_lvds_rx_attr[i])
			break;

		sysfs_remove_file_from_group(&dev->kobj,
					     aic_lvds_rx_attr[i], NULL);
	}
}

static int aic_lvds_rx_subdev_register(struct aic_lvds_rx *lvds,
				       u32 video_idx, u32 ch)
{
	struct aic_lvds_rx_link *link = &lvds->link[ch];
	struct v4l2_subdev *subdev = &link->subdev;
	int ret;

	v4l2_subdev_init(subdev, &aic_lvds_rx_subdev_ops);
	subdev->flags = V4L2_SUBDEV_FL_HAS_DEVNODE | V4L2_SUBDEV_FL_HAS_EVENTS;
	subdev->entity.function = MEDIA_ENT_F_VID_IF_BRIDGE;
	subdev->entity.ops = &aic_lvds_rx_entity_ops;
	subdev->owner = THIS_MODULE;
	snprintf(subdev->name, sizeof(subdev->name),
		 LVDS_RX_NAME "-sd%u", video_idx);
	v4l2_set_subdevdata(subdev, link);

	/* The sink pad has no V4L2 source subdev to bind to (the LVDS input
	 * comes from an external board), so MUST_CONNECT is not set here,
	 * otherwise media_pipeline_start() fails with -ENOLINK on streamon.
	 */
	link->subdev_pads[LVDS_RX_SUBDEV_SINK].flags = MEDIA_PAD_FL_SINK;
	link->subdev_pads[LVDS_RX_SUBDEV_SOURCE].flags = MEDIA_PAD_FL_SOURCE;

	ret = media_entity_pads_init(&subdev->entity, LVDS_RX_SUBDEV_PAD_NUM,
				     link->subdev_pads);
	if (ret < 0) {
		dev_err(lvds->dev,
			"video%u (ch%u): failed to init subdev pads: %d\n",
			video_idx, ch, ret);
		return ret;
	}

	ret = v4l2_device_register_subdev(&lvds->v4l2, subdev);
	if (ret < 0) {
		dev_err(lvds->dev,
			"video%u (ch%u): failed to register subdev: %d\n",
			video_idx, ch, ret);
		return ret;
	}

	return 0;
}

static int aic_lvds_rx_media_link_register(struct aic_lvds_rx *lvds,
					   u32 video_idx, u32 ch)
{
	struct aic_lvds_rx_link *link = &lvds->link[ch];
	int ret;

	link->vdev_pad.flags = MEDIA_PAD_FL_SINK | MEDIA_PAD_FL_MUST_CONNECT;
	ret = media_entity_pads_init(&link->vdev.entity, 1, &link->vdev_pad);
	if (ret < 0) {
		dev_err(lvds->dev,
			"video%u (ch%u): failed to init video pad: %d\n",
			video_idx, ch, ret);
		return ret;
	}

	ret = media_create_pad_link(&link->subdev.entity, LVDS_RX_SUBDEV_SOURCE,
				    &link->vdev.entity, 0,
				    MEDIA_LNK_FL_ENABLED |
				    MEDIA_LNK_FL_IMMUTABLE);
	if (ret) {
		dev_err(lvds->dev,
			"video%u (ch%u): failed to create media link: %d\n",
			video_idx, ch, ret);
		return ret;
	}

	return 0;
}

/* Undo one complete capture path.  Unregistering either entity also removes
 * the media link between them, so the link needs no separate teardown.
 */
static void aic_lvds_rx_unregister_path(struct aic_lvds_rx *lvds,
					u32 video_idx)
{
	u32 ch = lvds_rx_get_video_ch(lvds, video_idx);

	/* Stops a running stream and releases the queue when it has an owner.
	 * v4l2_device_unregister() unregisters the subdev later, after
	 * hw_disable() stops the interrupt handler.
	 */
	vb2_video_unregister_device(&lvds->link[ch].vdev);
}

static void aic_lvds_rx_unregister_paths(struct aic_lvds_rx *lvds,
					 u32 registered)
{
	while (registered--)
		aic_lvds_rx_unregister_path(lvds, registered);
}

/* Register one capture path: subdev, VB2 queue, video node and media link.
 * On failure, unwind this path in reverse so the caller rolls back only
 * complete paths.
 */
static int aic_lvds_rx_register_path(struct aic_lvds_rx *lvds, u32 video_idx)
{
	u32 ch = lvds_rx_get_video_ch(lvds, video_idx);
	int ret;

	ret = aic_lvds_rx_subdev_register(lvds, video_idx, ch);
	if (ret)
		return ret;

	ret = aic_lvds_rx_buf_register(lvds, video_idx, ch);
	if (ret)
		goto err_subdev;

	ret = aic_lvds_rx_video_register(lvds, video_idx, ch);
	if (ret)
		goto err_buf;

	ret = aic_lvds_rx_media_link_register(lvds, video_idx, ch);
	if (ret)
		goto err_video;

	return 0;

err_video:
	video_unregister_device(&lvds->link[ch].vdev);
err_buf:
	aic_lvds_rx_buf_unregister(lvds, ch);
err_subdev:
	v4l2_device_unregister_subdev(&lvds->link[ch].subdev);
	return ret;
}

static int aic_lvds_rx_register_paths(struct aic_lvds_rx *lvds,
				      u32 video_count)
{
	u32 video_idx;
	int ret;

	for (video_idx = 0; video_idx < video_count; video_idx++) {
		ret = aic_lvds_rx_register_path(lvds, video_idx);
		if (ret) {
			aic_lvds_rx_unregister_paths(lvds, video_idx);
			return ret;
		}
	}

	return 0;
}

static int aic_lvds_rx_register_device(struct aic_lvds_rx *lvds)
{
	struct device *dev = lvds->dev;
	u32 video_count = lvds_rx_get_video_count(lvds);
	int ret;

	/* Initialize media device */
	lvds->mdev.dev = dev;
	strscpy(lvds->mdev.model, "ArtInChip LVDS Rx",
		sizeof(lvds->mdev.model));
	lvds->mdev.hw_revision = 1;
	media_device_init(&lvds->mdev);
	lvds->v4l2.mdev = &lvds->mdev;

	/* Register V4L2 device */
	ret = v4l2_device_register(dev, &lvds->v4l2);
	if (ret) {
		dev_err(dev, "Couldn't register the v4l2 device\n");
		goto err_media_cleanup;
	}

	ret = aic_lvds_rx_register_paths(lvds, video_count);
	if (ret)
		goto err_v4l2;

	/* Register subdev nodes (creates /dev/v4l-subdevX) */
	ret = v4l2_device_register_subdev_nodes(&lvds->v4l2);
	if (ret < 0) {
		dev_err(dev, "Couldn't register subdev nodes\n");
		goto err_paths;
	}

	/* Register media device */
	ret = media_device_register(&lvds->mdev);
	if (ret) {
		dev_err(dev, "Couldn't register media device\n");
		goto err_paths;
	}

	return 0;

err_paths:
	aic_lvds_rx_unregister_paths(lvds, video_count);
err_v4l2:
	v4l2_device_unregister(&lvds->v4l2);
err_media_cleanup:
	media_device_cleanup(&lvds->mdev);
	return ret;
}

static void aic_lvds_rx_unregister_device(struct aic_lvds_rx *lvds)
{
	v4l2_device_unregister(&lvds->v4l2);
	media_device_unregister(&lvds->mdev);
	media_device_cleanup(&lvds->mdev);
}

static int aic_lvds_rx_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct aic_lvds_rx *lvds;
	unsigned long flags;
	u32 ch;
	int ret;

	lvds = devm_kzalloc(dev, sizeof(*lvds), GFP_KERNEL);
	if (!lvds)
		return -ENOMEM;

	platform_set_drvdata(pdev, lvds);
	lvds->dev = dev;

	mutex_init(&lvds->power_lock);
	spin_lock_init(&lvds->hw_lock);
	for (ch = 0; ch < LVDS_RX_MAX_CH; ch++) {
		mutex_init(&lvds->link[ch].lock);
		spin_lock_init(&lvds->link[ch].qlock);
	}

	ret = aic_lvds_rx_parse_dt(pdev, lvds);
	if (ret < 0)
		goto err_destroy_locks;

	/* Set the initial state before the IRQ is requested, so no interrupt
	 * handler can see an undefined state.
	 */
	mutex_lock(&lvds->power_lock);
	lvds->power_state = LVDS_RX_POWER_OFF;
	mutex_unlock(&lvds->power_lock);

	for (ch = 0; ch < LVDS_RX_MAX_CH; ch++) {
		if (!lvds_rx_owns_video(lvds, ch))
			continue;
		spin_lock_irqsave(&lvds->link[ch].qlock, flags);
		lvds->link[ch].state = LVDS_RX_LINK_IDLE;
		spin_unlock_irqrestore(&lvds->link[ch].qlock, flags);
	}

	/* vb2 allocates the capture buffers on this device (q->dev), not on the
	 * video node's own struct device.
	 */
	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32));
	if (ret) {
		dev_err(dev, "Couldn't set the DMA mask\n");
		goto err_destroy_locks;
	}

	/* Request IRQ.  It stays disabled until hw_enable() enables it. */
	ret = devm_request_irq(dev, lvds->irq, aic_lvds_rx_isr,
			       IRQF_NO_AUTOEN, dev_name(dev), lvds);
	if (ret) {
		dev_err(dev, "Couldn't register our interrupt\n");
		goto err_destroy_locks;
	}

	ret = aic_lvds_rx_register_device(lvds);
	if (ret)
		goto err_destroy_locks;

	ret = aic_lvds_rx_sysfs_create(dev);
	if (ret < 0)
		goto err_unregister_device;

	/* Enable hardware and PM runtime */
	ret = aic_lvds_rx_hw_enable(lvds);
	if (ret) {
		dev_err(dev, "Couldn't enable LVDS Rx HW\n");
		goto err_sysfs;
	}

	pm_runtime_set_active(dev);
	pm_runtime_get_noresume(dev);
	pm_runtime_enable(dev);
	pm_runtime_set_autosuspend_delay(dev, 1000);
	pm_runtime_use_autosuspend(dev);
	if (!runtime_pm)
		pm_runtime_forbid(dev);	/* keep the controller powered */
	pm_runtime_mark_last_busy(dev);
	pm_runtime_put_autosuspend(dev);

	dev_info(dev, "ArtInChip LVDS Rx V1.0 loaded\n");
	return 0;

err_sysfs:
	aic_lvds_rx_sysfs_remove(dev);
err_unregister_device:
	aic_lvds_rx_unregister_paths(lvds, lvds_rx_get_video_count(lvds));
	aic_lvds_rx_unregister_device(lvds);
err_destroy_locks:
	for (ch = 0; ch < LVDS_RX_MAX_CH; ch++)
		mutex_destroy(&lvds->link[ch].lock);
	mutex_destroy(&lvds->power_lock);
	return ret;
}

static int aic_lvds_rx_remove(struct platform_device *pdev)
{
	struct aic_lvds_rx *lvds = platform_get_drvdata(pdev);
	unsigned long flags;
	u32 ch;

	aic_lvds_rx_sysfs_remove(&pdev->dev);

	/* Stop every stream while the clock, the interrupt and the media graph
	 * still exist: stop_streaming() tears the pipeline down.
	 * v4l2_device_unregister() unregisters the subdevs below, after
	 * hw_disable() stops the interrupt handler.
	 */
	aic_lvds_rx_unregister_paths(lvds, lvds_rx_get_video_count(lvds));

	pm_runtime_disable(&pdev->dev);
	if (!runtime_pm)
		pm_runtime_allow(&pdev->dev);	/* balance the probe forbid */
	pm_runtime_set_suspended(&pdev->dev);

	/* aic_lvds_rx_unregister_paths() has stopped every stream.  Warn under
	 * qlock if a link is still streaming.  qlock is a spinlock, so it must
	 * be released before hw_disable(), which sleeps while it takes
	 * power_lock.
	 */
	for (ch = 0; ch < LVDS_RX_MAX_CH; ch++) {
		if (!lvds_rx_owns_video(lvds, ch))
			continue;
		spin_lock_irqsave(&lvds->link[ch].qlock, flags);
		WARN_ONCE(lvds->link[ch].state != LVDS_RX_LINK_IDLE,
			  "disabling LVDS Rx ch%u with a stream running\n", ch);
		spin_unlock_irqrestore(&lvds->link[ch].qlock, flags);
	}

	aic_lvds_rx_hw_disable(lvds);

	aic_lvds_rx_unregister_device(lvds);

	for (ch = 0; ch < LVDS_RX_MAX_CH; ch++)
		mutex_destroy(&lvds->link[ch].lock);
	mutex_destroy(&lvds->power_lock);
	return 0;
}

/* ===========================================================================
 * Power management
 * =========================================================================== */

#ifdef CONFIG_PM

static int aic_lvds_rx_pm_suspend(struct device *dev)
{
	struct aic_lvds_rx *lvds = dev_get_drvdata(dev);
	unsigned long flags;
	int busy_ch = -1;
	u32 ch;

	/* Hold every owning link mutex so start/stop cannot change the state
	 * while the controller is checked and powered down.
	 */
	for (ch = 0; ch < LVDS_RX_MAX_CH; ch++)
		if (lvds_rx_owns_video(lvds, ch))
			mutex_lock(&lvds->link[ch].lock);

	for (ch = 0; ch < LVDS_RX_MAX_CH; ch++) {
		if (!lvds_rx_owns_video(lvds, ch))
			continue;

		spin_lock_irqsave(&lvds->link[ch].qlock, flags);
		if (busy_ch < 0 && lvds->link[ch].state != LVDS_RX_LINK_IDLE)
			busy_ch = ch;
		spin_unlock_irqrestore(&lvds->link[ch].qlock, flags);
	}

	if (busy_ch >= 0) {
		while (ch--) {
			if (lvds_rx_owns_video(lvds, ch))
				mutex_unlock(&lvds->link[ch].lock);
		}
		dev_err(dev, "LVDS Rx CH%d is busy, failed to suspend\n",
			busy_ch);
		return -EBUSY;
	}

	/* hw_disable() returns early when the controller is already off. */
	aic_lvds_rx_hw_disable(lvds);

	while (ch--) {
		if (lvds_rx_owns_video(lvds, ch))
			mutex_unlock(&lvds->link[ch].lock);
	}
	return 0;
}

static int aic_lvds_rx_pm_resume(struct device *dev)
{
	struct aic_lvds_rx *lvds = dev_get_drvdata(dev);

	/* Runtime PM owns the powered-down state here: the PM core leaves
	 * runtime_status suspended across system sleep, so enabling the
	 * hardware would keep it on with no autosuspend left to turn it off.
	 * Wait for the next open() to trigger runtime_resume().
	 */
	if (pm_runtime_suspended(dev))
		return 0;

	return aic_lvds_rx_hw_enable(lvds);
}

/* Never take a link mutex here: open() calls pm_runtime_resume_and_get()
 * while holding it, and the resume callback may run inline in that
 * context.
 */
static int aic_lvds_rx_runtime_suspend(struct device *dev)
{
	struct aic_lvds_rx *lvds = dev_get_drvdata(dev);
	unsigned long flags;
	bool busy = false;
	u32 ch;

	for (ch = 0; ch < LVDS_RX_MAX_CH; ch++) {
		if (!lvds_rx_owns_video(lvds, ch))
			continue;

		spin_lock_irqsave(&lvds->link[ch].qlock, flags);
		if (lvds->link[ch].state != LVDS_RX_LINK_IDLE)
			busy = true;
		spin_unlock_irqrestore(&lvds->link[ch].qlock, flags);
	}

	if (busy)
		return -EBUSY;	/* a stream must hold an open fd */

	aic_lvds_rx_hw_disable(lvds);
	return 0;
}

static int aic_lvds_rx_runtime_resume(struct device *dev)
{
	struct aic_lvds_rx *lvds = dev_get_drvdata(dev);

	return aic_lvds_rx_hw_enable(lvds);
}

static const struct dev_pm_ops aic_lvds_rx_pm_ops = {
	SET_SYSTEM_SLEEP_PM_OPS(aic_lvds_rx_pm_suspend, aic_lvds_rx_pm_resume)
	SET_RUNTIME_PM_OPS(aic_lvds_rx_runtime_suspend,
			   aic_lvds_rx_runtime_resume, NULL)
};
#endif

static const struct of_device_id aic_lvds_rx_of_match[] = {
	{ .compatible = "artinchip,aic-lvds-rx-v1.0" },
	{ /* Sentinel */ }
};
MODULE_DEVICE_TABLE(of, aic_lvds_rx_of_match);

static struct platform_driver aic_lvds_rx_driver = {
	.probe	= aic_lvds_rx_probe,
	.remove	= aic_lvds_rx_remove,
	.driver	= {
		.name		= LVDS_RX_NAME,
		.of_match_table	= aic_lvds_rx_of_match,
#ifdef CONFIG_PM
		.pm		= &aic_lvds_rx_pm_ops,
#endif
	},
};
module_platform_driver(aic_lvds_rx_driver);

MODULE_DESCRIPTION("ArtInChip LVDS Rx Driver");
MODULE_AUTHOR("Matteo <duanmt@artinchip.com>");
MODULE_LICENSE("GPL");
