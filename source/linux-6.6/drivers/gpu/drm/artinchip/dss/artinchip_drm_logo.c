// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 * Authors:  Huahui <huahui.mai@artinchip.com>
 */

#include <linux/io.h>
#include <linux/jiffies.h>
#include <linux/list.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/workqueue.h>

#include <drm/drm_atomic.h>
#include <drm/drm_atomic_helper.h>
#include <drm/drm_atomic_uapi.h>
#include <drm/drm_connector.h>
#include <drm/drm_crtc.h>
#include <drm/drm_encoder.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_framebuffer.h>
#include <drm/drm_gem.h>
#include <drm/drm_gem_dma_helper.h>
#include <drm/drm_gem_framebuffer_helper.h>
#include <drm/drm_modeset_helper.h>
#include <drm/drm_modeset_lock.h>
#include <drm/drm_probe_helper.h>

#include "artinchip_drm_drv.h"
#include "artinchip_de.h"

struct artinchip_logo_fb {
	struct drm_framebuffer fb;
};

struct artinchip_logo_state {
	struct drm_device *drm;
	struct delayed_work release_work;
	struct drm_gem_object *pending_obj;
	bool release_carveout;
};

static struct artinchip_logo_state artinchip_logo;

static void artinchip_logo_gem_free(struct drm_gem_object *obj)
{
	struct drm_gem_dma_object *gem = to_drm_gem_dma_obj(obj);

	if (artinchip_logo.release_carveout && gem->vaddr)
		free_reserved_area(gem->vaddr, gem->vaddr + obj->size,
				   -1, "logo");

	drm_gem_object_release(obj);
	kfree(gem);
}

static const struct drm_gem_object_funcs artinchip_logo_gem_funcs = {
	.free = artinchip_logo_gem_free,
};

static void artinchip_logo_release_work(struct work_struct *work)
{
	struct artinchip_logo_state *logo =
		container_of(work, struct artinchip_logo_state, release_work.work);

	if (logo->pending_obj) {
		drm_gem_object_put(logo->pending_obj);
		logo->pending_obj = NULL;
	}
}

static void artinchip_logo_fb_destroy(struct drm_framebuffer *fb)
{
	struct artinchip_logo_fb *lfb = container_of(fb, struct artinchip_logo_fb, fb);
	struct drm_gem_object *obj = fb->obj[0];

	fb->obj[0] = NULL;
	drm_framebuffer_cleanup(fb);

	if (obj) {
		if (artinchip_logo.release_carveout) {
			artinchip_logo.pending_obj = obj;
			schedule_delayed_work(&artinchip_logo.release_work, HZ);
		} else {
			drm_gem_object_put(obj);
		}
	}

	kfree(lfb);
}

static const struct drm_framebuffer_funcs artinchip_logo_fb_funcs = {
	.destroy = artinchip_logo_fb_destroy,
};

int artinchip_drm_logo_atomic_check(struct drm_device *dev,
				    struct drm_atomic_state *state)
{
	struct drm_crtc *crtc;
	struct drm_crtc_state *crtc_state;
	int i, ret;

	ret = drm_atomic_helper_check(dev, state);
	if (ret)
		return ret;

	for_each_new_crtc_in_state(state, crtc, crtc_state, i) {
		struct artinchip_crtc_state *astate =
			to_artinchip_crtc_state(crtc_state);

		if (!astate->takeover_state)
			continue;

		crtc_state->mode_changed = false;
		crtc_state->active_changed = false;
		crtc_state->connectors_changed = false;
	}

	return 0;
}

static const struct drm_mode_config_funcs artinchip_logo_mode_funcs = {
	.fb_create = drm_gem_fb_create,
	.atomic_check = artinchip_drm_logo_atomic_check,
	.atomic_commit = drm_atomic_helper_commit,
};

static struct drm_connector *
artinchip_logo_find_connector(struct drm_device *drm, struct drm_crtc **crtc_out)
{
	struct drm_connector_list_iter iter;
	struct drm_connector *connector;

	drm_connector_list_iter_begin(drm, &iter);
	drm_for_each_connector_iter(connector, &iter) {
		struct drm_encoder *encoder;
		struct drm_crtc *crtc;

		mutex_lock(&drm->mode_config.mutex);
		drm_helper_probe_single_connector_modes(connector, 0, 0);
		mutex_unlock(&drm->mode_config.mutex);

		if (list_empty(&connector->modes))
			continue;

		drm_connector_for_each_possible_encoder(connector, encoder) {
			drm_for_each_crtc(crtc, drm) {
				struct disp_port *dp;

				if (!crtc->primary || !drm_encoder_crtc_ok(encoder, crtc))
					continue;

				dp = crtc_to_disp_port(crtc);
				if (!is_dp_needs_crtc(dp))
					continue;

				*crtc_out = crtc;
				drm_connector_list_iter_end(&iter);
				return connector;
			}
		}
	}
	drm_connector_list_iter_end(&iter);

	return NULL;
}

static struct drm_gem_dma_object *
artinchip_logo_create_gem(struct drm_device *drm, const struct resource *res,
		    size_t pitch, unsigned int height)
{
	struct drm_gem_dma_object *gem;
	size_t size = resource_size(res);
	size_t needed = pitch * height;

	if (!IS_ALIGNED(res->start, PAGE_SIZE) ||
	    !IS_ALIGNED(size, PAGE_SIZE) || needed > size)
		return ERR_PTR(-EINVAL);

	gem = kzalloc(sizeof(*gem), GFP_KERNEL);
	if (!gem)
		return ERR_PTR(-ENOMEM);

	drm_gem_private_object_init(drm, &gem->base, size);
	gem->base.funcs = &artinchip_logo_gem_funcs;
	gem->dma_addr = res->start;
	gem->vaddr = phys_to_virt(res->start);

	return gem;
}

static struct artinchip_logo_fb *
artinchip_logo_create_fb(struct drm_device *drm, struct drm_gem_dma_object *gem,
		   const struct drm_display_mode *mode)
{
	struct artinchip_logo_fb *lfb;
	struct drm_mode_fb_cmd2 mode_cmd = { };
	int ret;

	lfb = kzalloc(sizeof(*lfb), GFP_KERNEL);
	if (!lfb)
		return ERR_PTR(-ENOMEM);

	mode_cmd.width = mode->hdisplay;
	mode_cmd.height = mode->vdisplay;
	mode_cmd.pitches[0] = ALIGN(mode->hdisplay * 4, 8);
	mode_cmd.pixel_format = DRM_FORMAT_ARGB8888;

	drm_helper_mode_fill_fb_struct(drm, &lfb->fb, &mode_cmd);
	if (!lfb->fb.format) {
		kfree(lfb);
		return ERR_PTR(-EINVAL);
	}

	lfb->fb.obj[0] = &gem->base;
	ret = drm_framebuffer_init(drm, &lfb->fb, &artinchip_logo_fb_funcs);
	if (ret) {
		kfree(lfb);
		return ERR_PTR(ret);
	}

	return lfb;
}

static int artinchip_logo_commit(struct drm_device *drm, struct drm_crtc *crtc,
			   struct drm_connector *connector,
			   const struct drm_display_mode *mode,
			   struct artinchip_logo_fb *lfb,
			   bool handover)
{
	struct drm_modeset_acquire_ctx ctx;
	struct drm_atomic_state *state = NULL;
	struct drm_connector_state *conn_state;
	struct drm_crtc_state *crtc_state;
	struct drm_plane_state *plane_state;
	struct drm_encoder *encoder;
	bool fb_committed = false;
	int ret = 0;

	drm_modeset_acquire_init(&ctx, 0);

	for (;;) {
		state = drm_atomic_state_alloc(drm);
		if (!state) {
			ret = -ENOMEM;
			break;
		}
		state->allow_modeset = true;
		state->acquire_ctx = &ctx;

		crtc_state = drm_atomic_get_crtc_state(state, crtc);
		if (IS_ERR(crtc_state)) {
			ret = PTR_ERR(crtc_state);
			break;
		}

		ret = drm_atomic_set_mode_for_crtc(crtc_state, mode);
		if (ret)
			break;
		crtc_state->active = true;
		if (handover)
			to_artinchip_crtc_state(crtc_state)->takeover_state = true;

		plane_state = drm_atomic_get_plane_state(state, crtc->primary);
		if (IS_ERR(plane_state)) {
			ret = PTR_ERR(plane_state);
			break;
		}

		ret = drm_atomic_set_crtc_for_plane(plane_state, crtc);
		if (ret)
			break;
		drm_atomic_set_fb_for_plane(plane_state, &lfb->fb);
		plane_state->src_x = 0;
		plane_state->src_y = 0;
		plane_state->src_w = (uint64_t)lfb->fb.width << 16;
		plane_state->src_h = (uint64_t)lfb->fb.height << 16;
		plane_state->crtc_x = 0;
		plane_state->crtc_y = 0;
		plane_state->crtc_w = mode->hdisplay;
		plane_state->crtc_h = mode->vdisplay;

		conn_state = drm_atomic_get_connector_state(state, connector);
		if (IS_ERR(conn_state)) {
			ret = PTR_ERR(conn_state);
			break;
		}

		ret = drm_atomic_set_crtc_for_connector(conn_state, crtc);
		if (ret)
			break;

		ret = drm_atomic_check_only(state);
		if (ret != -EDEADLK)
			break;

		drm_atomic_state_clear(state);
		drm_atomic_state_put(state);
		state = NULL;

		ret = drm_modeset_backoff(&ctx);
		if (ret)
			break;
	}

	if (ret)
		goto out;

	encoder = conn_state->best_encoder;
	if (!encoder) {
		ret = -ENODEV;
		goto out;
	}

	if (handover) {
		ret = artinchip_crtc_splash_handover(crtc,
						     &crtc_state->adjusted_mode);
		if (ret)
			goto out;

		if (encoder->helper_private &&
		    encoder->helper_private->splash_handover) {
			ret = encoder->helper_private->splash_handover(encoder);
			if (ret)
				goto out;
		}
	}

	ret = drm_atomic_commit(state);
	if (ret)
		goto out;

	if (handover)
		artinchip_logo.release_carveout = true;
	drm_framebuffer_put(&lfb->fb);
	fb_committed = true;

out:
	if (state)
		drm_atomic_state_put(state);
	drm_modeset_drop_locks(&ctx);
	drm_modeset_acquire_fini(&ctx);

	return ret ? ret : (fb_committed ? 0 : -EINVAL);
}

#if !IS_ENABLED(CONFIG_DRM_FBDEV_EMULATION)
static struct drm_gem_dma_object *
artinchip_logo_create_dma_gem(struct drm_device *drm, size_t size)
{
	struct drm_gem_dma_object *gem;

	gem = drm_gem_dma_create(drm, size);
	if (IS_ERR(gem))
		return gem;

	/* dma_alloc_wc() does not guarantee zeroed memory. */
	memset(gem->vaddr, 0, gem->base.size);

	return gem;
}

static int artinchip_logo_blank_init(struct drm_device *drm)
{
	struct device *dev = drm->dev;
	struct artinchip_logo_fb *lfb;
	struct drm_gem_dma_object *gem;
	struct drm_connector *connector;
	struct drm_crtc *crtc;
	struct drm_display_mode *mode;
	size_t size;
	int ret;

	connector = artinchip_logo_find_connector(drm, &crtc);
	if (!connector) {
		dev_warn(dev, "no connector with mode, skip blank init\n");
		return 0;
	}

	mode = list_first_entry(&connector->modes, struct drm_display_mode,
				head);
	size = ALIGN(mode->hdisplay * 4, 8) * mode->vdisplay;

	gem = artinchip_logo_create_dma_gem(drm, size);
	if (IS_ERR(gem)) {
		dev_err(dev, "failed to create blank GEM: %ld\n", PTR_ERR(gem));
		return PTR_ERR(gem);
	}

	lfb = artinchip_logo_create_fb(drm, gem, mode);
	if (IS_ERR(lfb)) {
		ret = PTR_ERR(lfb);
		drm_gem_object_put(&gem->base);
		dev_err(dev, "failed to create blank fb: %d\n", ret);
		return ret;
	}

	INIT_DELAYED_WORK(&artinchip_logo.release_work,
			  artinchip_logo_release_work);
	artinchip_logo.drm = drm;
	artinchip_logo.pending_obj = NULL;
	artinchip_logo.release_carveout = false;

	ret = artinchip_logo_commit(drm, crtc, connector, mode, lfb, false);
	if (ret) {
		drm_framebuffer_put(&lfb->fb);
		dev_err(dev, "blank init failed: %d\n", ret);
		return ret;
	}

	dev_info(dev, "blank init: %dx%d\n", mode->hdisplay, mode->vdisplay);

	return 0;
}
#endif

int artinchip_drm_logo_takeover(struct drm_device *drm)
{
	struct device *dev = drm->dev;
	struct device_node *np;
	struct resource res;
	struct artinchip_logo_fb *lfb;
	struct drm_gem_dma_object *gem;
	struct drm_connector *connector;
	struct drm_crtc *crtc;
	struct drm_display_mode *mode;
	int ret;

	np = of_find_node_by_name(NULL, "aic-logo");
	if (!np) {
#if IS_ENABLED(CONFIG_DRM_FBDEV_EMULATION)
		return 0;
#else
		return artinchip_logo_blank_init(drm);
#endif
	}

	ret = of_address_to_resource(np, 0, &res);
	of_node_put(np);
	if (ret) {
		dev_err(dev, "failed to parse aic-logo: %d\n", ret);
		return ret;
	}

	connector = artinchip_logo_find_connector(drm, &crtc);
	if (!connector) {
		dev_warn(dev, "no connector with mode, skip logo takeover\n");
		return 0;
	}

	mode = list_first_entry(&connector->modes, struct drm_display_mode,
				head);
	gem = artinchip_logo_create_gem(drm, &res, ALIGN(mode->hdisplay * 4, 8),
				  mode->vdisplay);
	if (IS_ERR(gem)) {
		dev_err(dev, "failed to create logo GEM: %ld\n", PTR_ERR(gem));
		return PTR_ERR(gem);
	}

	lfb = artinchip_logo_create_fb(drm, gem, mode);
	if (IS_ERR(lfb)) {
		ret = PTR_ERR(lfb);
		drm_gem_object_put(&gem->base);
		dev_err(dev, "failed to create logo fb: %d\n", ret);
		return ret;
	}

	INIT_DELAYED_WORK(&artinchip_logo.release_work, artinchip_logo_release_work);
	artinchip_logo.drm = drm;
	artinchip_logo.pending_obj = NULL;
	artinchip_logo.release_carveout = false;

	/* The wrapper is installed once and stays for the lifetime of the device. */
	drm->mode_config.funcs = &artinchip_logo_mode_funcs;

	ret = artinchip_logo_commit(drm, crtc, connector, mode, lfb, true);
	if (ret) {
		drm_framebuffer_put(&lfb->fb);
		dev_err(dev, "logo takeover failed: %d\n", ret);
		return ret;
	}

	dev_info(dev, "logo taken over from aic-logo, %dx%d\n",
		 mode->hdisplay, mode->vdisplay);

	return 0;
}

void artinchip_drm_logo_cleanup(struct drm_device *drm)
{
	if (artinchip_logo.drm != drm)
		return;

	cancel_delayed_work_sync(&artinchip_logo.release_work);

	if (artinchip_logo.pending_obj) {
		drm_gem_object_put(artinchip_logo.pending_obj);
		artinchip_logo.pending_obj = NULL;
	}

	artinchip_logo.drm = NULL;
	artinchip_logo.release_carveout = false;
}
