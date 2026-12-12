// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 * Authors:  Huahui <huahui.mai@artinchip.com>
 */

#include <linux/component.h>
#include <linux/device.h>
#include <linux/io.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/of_graph.h>
#include <linux/dma-mapping.h>
#include <linux/spinlock.h>

#include <drm/drm_atomic.h>
#include <drm/drm_atomic_helper.h>
#include <drm/drm_fb_dma_helper.h>
#include <drm/drm_fb_helper.h>
#include <drm/drm_fbdev_dma.h>
#include <drm/drm_gem_dma_helper.h>
#include <drm/drm_gem_framebuffer_helper.h>
#include <drm/drm_managed.h>
#include <drm/drm_probe_helper.h>
#include <drm/drm_vblank.h>
#include <drm/drm_of.h>

#include <drm/artinchip_drm.h>

#include "artinchip_drm_drv.h"
#include "artinchip_cmdq_helper.h"
#include "artinchip_de.h"

static int artinchip_gem_dumb_create(struct drm_file *file_priv,
				     struct drm_device *drm,
				     struct drm_mode_create_dumb *args)
{
	args->pitch = ALIGN(DIV_ROUND_UP(args->width * args->bpp, 8), 8);

	return drm_gem_dma_dumb_create_internal(file_priv, drm, args);
}

DEFINE_DRM_GEM_DMA_FOPS(artinchip_drm_driver_fops);

int artinchip_wait_line_event_ioctl(struct drm_device *dev, void *data,
			      struct drm_file *file_priv)
{
	struct drm_artinchip_wait_line *arg = data;
	struct artinchip_pending_line_event *e;
	struct drm_crtc *crtc;
	struct disp_port *dp;
	unsigned long flags;

	crtc = drm_crtc_find(dev, file_priv, arg->crtc_id);
	if (!crtc)
		return -ENOENT;

	dp = crtc_to_disp_port(crtc);

	e = kzalloc(sizeof(*e), GFP_KERNEL);
	if (!e)
		return -ENOMEM;

	e->event.base.type   = DRM_ARTINCHIP_LINE_EVENT;
	e->event.base.length = sizeof(e->event);

	if (drm_event_reserve_init(dev, file_priv, &e->base, &e->event.base) < 0) {
		kfree(e);
		return -ENOMEM;
	}

	spin_lock_irqsave(&dev->event_lock, flags);
	if (dp->line_event) {
		spin_unlock_irqrestore(&dev->event_lock, flags);
		drm_event_cancel_free(dev, &e->base);
		return -EBUSY;
	}
	dp->line_event = e;
	spin_unlock_irqrestore(&dev->event_lock, flags);

	return 0;
}

static const struct drm_ioctl_desc artinchip_ioctls[] = {
	DRM_IOCTL_DEF_DRV(ARTINCHIP_WAIT_LINE_EVENT, artinchip_wait_line_event_ioctl,
			  DRM_RENDER_ALLOW),
};

static struct drm_driver artinchip_drm_drv = {
	.driver_features	= DRIVER_MODESET | DRIVER_GEM | DRIVER_ATOMIC,
	.fops			= &artinchip_drm_driver_fops,
	/* GEM Operations */
	DRM_GEM_DMA_DRIVER_OPS_WITH_DUMB_CREATE(artinchip_gem_dumb_create),

	.ioctls			= artinchip_ioctls,
	.num_ioctls		= ARRAY_SIZE(artinchip_ioctls),

	.name			= "artinchip",
	.desc			= "ArtInChip Display Engine",
	.date			= "20241106",
	.major			= 1,
	.minor			= 0,
};

static int aic_compare_of(struct device *dev, void *data)
{
	struct device_node *np = data;

	if (!strncmp(dev->driver->name, "artinchip-de", sizeof("artinchip-de")))
		np = np->parent->parent;

	return dev->of_node == np;
}

static const struct drm_mode_config_funcs artinchip_mode_funcs = {
	.fb_create = drm_gem_fb_create,
	.atomic_check = drm_atomic_helper_check,
	.atomic_commit = drm_atomic_helper_commit,
};

static void artinchip_cmdq_commit_finish(struct drm_atomic_state *old_state)
{
	struct drm_crtc *crtc;
	struct drm_crtc_state *old_crtc_state;
	int i, ret;

	for_each_old_crtc_in_state(old_state, crtc, old_crtc_state, i) {
		struct disp_port *dp = container_of(crtc, struct disp_port, crtc);
		struct cmdq_data *cmdq = dp->cmdq;

		if (!cmdq->client)
			continue;

		ret = wait_event_timeout(dp->commit, dp->commit_finish,
					 msecs_to_jiffies(100));

		WARN(!ret, "[CRTC:%d:%s] cmdq finish timed out\n",
		     crtc->base.id, crtc->name);

		if (!dp->timing_en) {
			/* Timing enable after layer and port config done */
			artinchip_crtc_timing_enable(dp, 1);
			dp->timing_en = true;
		}

		cmdq_client_destroy(cmdq, cmdq->client);
	}
}

static void artinchip_drm_atomic_commit_tail(struct drm_atomic_state *state)
{
	struct drm_device *dev = state->dev;

	drm_atomic_helper_commit_modeset_disables(dev, state);

	drm_atomic_helper_commit_modeset_enables(dev, state);

	drm_atomic_helper_commit_planes(dev, state,
					DRM_PLANE_COMMIT_ACTIVE_ONLY);

	artinchip_cmdq_commit_finish(state);

	drm_atomic_helper_commit_hw_done(state);

	drm_atomic_helper_wait_for_flip_done(dev, state);

	drm_atomic_helper_cleanup_planes(dev, state);
}

static const struct drm_mode_config_helper_funcs artinchip_mode_config_helpers = {
	.atomic_commit_tail = artinchip_drm_atomic_commit_tail,
};

static void artinchip_drm_mode_config_init(struct drm_device *drm)
{
	drm->mode_config.max_width = 4096;
	drm->mode_config.max_height = 4096;

	drm->mode_config.min_width = 2;
	drm->mode_config.min_height = 2;
	drm->mode_config.preferred_depth = 24;

	drm->mode_config.funcs = &artinchip_mode_funcs;
	drm->mode_config.helper_private = &artinchip_mode_config_helpers;
}

static int artinchip_drm_bind(struct device *dev)
{
	struct drm_device *drm;
	int ret;

	drm = drm_dev_alloc(&artinchip_drm_drv, dev);
	if (IS_ERR(drm))
		return PTR_ERR(drm);

	dev_set_drvdata(dev, drm);

	dev_set_drvdata(dev, drm);

	ret = drmm_mode_config_init(drm);
	if (ret)
		goto err_kms;

	artinchip_drm_mode_config_init(drm);

	ret = component_bind_all(dev, drm);
	if (ret)
		goto err_kms;

	ret = drm_vblank_init(drm, drm->mode_config.num_crtc);
	if (ret)
		goto unbind_all;

	drm_mode_config_reset(drm);

	drm_kms_helper_poll_init(drm);

	ret = drm_dev_register(drm, 0);
	if (ret)
		goto err_poll_fini;

	drm_fbdev_dma_setup(drm, 32);

	artinchip_drm_logo_takeover(drm);

	return 0;

err_poll_fini:
	drm_kms_helper_poll_fini(drm);
unbind_all:
	component_unbind_all(dev, NULL);
err_kms:
	dev_set_drvdata(dev, NULL);
	drm_dev_put(drm);

	return ret;
}

static void artinchip_drm_unbind(struct device *dev)
{
	struct drm_device *drm = dev_get_drvdata(dev);

	drm_dev_unregister(drm);

	drm_kms_helper_poll_fini(drm);

	drm_atomic_helper_shutdown(drm);

	component_unbind_all(dev, drm);

	artinchip_drm_logo_cleanup(drm);

	drm_dev_put(drm);

	dev_set_drvdata(dev, NULL);
}

static const struct component_master_ops artinchip_drm_ops = {
	.bind = artinchip_drm_bind,
	.unbind = artinchip_drm_unbind,
};

static int artinchip_drm_platform_probe(struct platform_device *pdev)
{
	int ret;

	ret = drm_of_component_probe(&pdev->dev, aic_compare_of, &artinchip_drm_ops);
	if (!ret)
		ret = dma_set_coherent_mask(&pdev->dev, DMA_BIT_MASK(32));

	return ret;
}

static int artinchip_drm_platform_remove(struct platform_device *pdev)
{
	component_master_del(&pdev->dev, &artinchip_drm_ops);
	return 0;
}

#ifdef CONFIG_PM_SLEEP
static int __maybe_unused artinchip_drm_pm_suspend(struct device *dev)
{
	return drm_mode_config_helper_suspend(dev_get_drvdata(dev));
}

static int __maybe_unused artinchip_drm_pm_resume(struct device *dev)
{
	drm_mode_config_helper_resume(dev_get_drvdata(dev));
	return 0;
}
#endif

static const struct dev_pm_ops artinchip_drm_pm_ops = {
	SET_SYSTEM_SLEEP_PM_OPS(artinchip_drm_pm_suspend, artinchip_drm_pm_resume)
};

static void artinchip_drm_platform_shutdown(struct platform_device *pdev)
{
	drm_atomic_helper_shutdown(platform_get_drvdata(pdev));
}

static const struct of_device_id drm_artinchip_dt_ids[] = {
	{ .compatible = "artinchip,display-subsystem", },
	{ /* sentinel */ },
};
MODULE_DEVICE_TABLE(of, drm_artinchip_dt_ids);

static struct platform_driver artinchip_drm_driver = {
	.driver = {
		.name = "drm-artinchip",
		.of_match_table = drm_artinchip_dt_ids,
		.pm = &artinchip_drm_pm_ops,
	},
	.probe = artinchip_drm_platform_probe,
	.remove = artinchip_drm_platform_remove,
	.shutdown = artinchip_drm_platform_shutdown,
};

static struct platform_driver * const drivers[] = {
#ifdef CONFIG_ARTINCHIP_LVDS
	&artinchip_lvds_driver,
#endif
#ifdef CONFIG_ARTINCHIP_RGB
	&artinchip_rgb_driver,
#endif
#ifdef CONFIG_ARTINCHIP_MIPI_DSI
	&artinchip_dsi_driver,
#endif
#ifdef CONFIG_ARTINCHIP_MIPI_DBI
	&artinchip_dbi_driver,
#endif
#ifdef CONFIG_ARTINCHIP_TVE
	&artinchip_tve_driver,
#endif
	&artinchip_de_driver,
	&artinchip_drm_driver,
};

static int __init artinchip_drm_init(void)
{
	return platform_register_drivers(drivers, ARRAY_SIZE(drivers));
}
module_init(artinchip_drm_init);

static void __exit artinchip_drm_exit(void)
{
	platform_unregister_drivers(drivers, ARRAY_SIZE(drivers));
}
module_exit(artinchip_drm_exit);
