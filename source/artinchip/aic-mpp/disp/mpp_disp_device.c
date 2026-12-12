/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 */

#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#include "mpp_disp_internal.h"
#include "ipc/client/mpp_disp_client.h"

/**
 * DOC: overview
 *
 * MPP Display - Device Management
 *
 * Owns device lifecycle (create/destroy), DRM resource management,
 * plane probing, and commit mode setup.
 */

struct prop_name_map {
	const char *name;
	size_t offset;
};

static const struct prop_name_map _prop_map[] = {
	{ "CRTC_ID", offsetof(struct mpp_disp_plane_prop_cache, crtc_id) },
	{ "FB_ID",   offsetof(struct mpp_disp_plane_prop_cache, fb_id) },
	{ "CRTC_X",  offsetof(struct mpp_disp_plane_prop_cache, crtc_x) },
	{ "CRTC_Y",  offsetof(struct mpp_disp_plane_prop_cache, crtc_y) },
	{ "CRTC_W",  offsetof(struct mpp_disp_plane_prop_cache, crtc_w) },
	{ "CRTC_H",  offsetof(struct mpp_disp_plane_prop_cache, crtc_h) },
	{ "SRC_X",   offsetof(struct mpp_disp_plane_prop_cache, src_x) },
	{ "SRC_Y",   offsetof(struct mpp_disp_plane_prop_cache, src_y) },
	{ "SRC_W",   offsetof(struct mpp_disp_plane_prop_cache, src_w) },
	{ "SRC_H",   offsetof(struct mpp_disp_plane_prop_cache, src_h) },
	{ "zpos",    offsetof(struct mpp_disp_plane_prop_cache, zpos) },
	{ "rect_zpos",  offsetof(struct mpp_disp_plane_prop_cache, rect_zpos) },
	{ "alpha_en",       offsetof(struct mpp_disp_plane_prop_cache, alpha_en) },
	{ "alpha_mode",     offsetof(struct mpp_disp_plane_prop_cache, alpha_mode) },
	{ "global_alpha",   offsetof(struct mpp_disp_plane_prop_cache, global_alpha) },
	{ "pixel blend mode", offsetof(struct mpp_disp_plane_prop_cache, blend_mode) },
};

/**
 * _probe_plane_props - Build the property ID cache, read the private props
 * @dev: Device object
 *
 * Query DRM plane properties to populate plane_info (layer_id, rect_zpos)
 * and prop_cache (CRTC_ID, FB_ID, CRTC_*, SRC_*, zpos).
 * Both use a single drmModeObjectGetProperties/drmModeGetProperty pass
 * per plane -- no extra ioctls.
 *
 * Return: 0 on success, negative errno on allocation failure.
 */
static int _probe_plane_props(struct mpp_disp_device *dev)
{
	int i;

	dev->prop_cache = calloc(dev->num_planes,
				 sizeof(struct mpp_disp_plane_prop_cache));
	if (!dev->prop_cache) {
		DISP_ERR("Failed to allocate prop_cache\n");
		return -ENOMEM;
	}
	dev->prop_cache_count = dev->num_planes;

	for (i = 0; i < dev->num_planes; i++) {
		drmModeObjectProperties *props;
		int j;

		dev->planes[i].layer_id   = 0;
		dev->planes[i].rect_zpos  = -1;
		dev->planes[i].is_primary = false;

		dev->prop_cache[i].plane_id = dev->planes[i].plane_id;

		props = drmModeObjectGetProperties(dev->drm_fd,
						   dev->planes[i].plane_id,
						   DRM_MODE_OBJECT_PLANE);
		if (!props) {
			DISP_WARN("Plane[%d] id=%u: failed to get properties\n",
			       i, dev->planes[i].plane_id);
			continue;
		}

		for (j = 0; j < props->count_props; j++) {
			drmModePropertyPtr p;

			p = drmModeGetProperty(dev->drm_fd, props->props[j]);
			if (!p)
				continue;

			/* Property ID cache: one-off name→offset lookup */
			for (size_t k = 0; k < ARRAY_SIZE(_prop_map); k++) {
				if (strncmp(p->name, _prop_map[k].name,
					    DRM_PROP_NAME_LEN) == 0) {
					uint32_t *field = (uint32_t *)((char *)&dev->prop_cache[i]
								       + _prop_map[k].offset);
					*field = p->prop_id;
					break;
				}
			}

			if (strncmp(p->name, "layer_id", DRM_PROP_NAME_LEN) == 0) {
				dev->planes[i].layer_id =
					(uint8_t)props->prop_values[j];
				DISP_DBG("Plane[%d] id=%u: layer_id=%u\n",
				       i, dev->planes[i].plane_id,
				       dev->planes[i].layer_id);
			} else if (strncmp(p->name, "rect_zpos",
					   DRM_PROP_NAME_LEN) == 0) {
				dev->planes[i].rect_zpos =
					(int8_t)props->prop_values[j];
				DISP_DBG("Plane[%d] id=%u: rect_zpos=%d\n",
				       i, dev->planes[i].plane_id,
				       dev->planes[i].rect_zpos);
			} else if (strncmp(p->name, "type", DRM_PROP_NAME_LEN) == 0) {
				dev->planes[i].is_primary =
					props->prop_values[j] == DRM_PLANE_TYPE_PRIMARY;
			}

			drmModeFreeProperty(p);
		}

		drmModeFreeObjectProperties(props);
	}

	return 0;
}

/**
 * mpp_disp_get_prop_id - Get DRM plane property ID by name
 * @drm_fd: DRM file descriptor
 * @plane_id: Plane ID
 * @name: Property name string
 *
 * Return: Property ID on success, 0 if not found.
 */
uint32_t mpp_disp_get_prop_id(int drm_fd, uint32_t plane_id, const char *name)
{
	drmModeObjectProperties *props;
	uint32_t prop_id = 0;
	int i;

	props = drmModeObjectGetProperties(drm_fd, plane_id,
					   DRM_MODE_OBJECT_PLANE);
	if (!props)
		return 0;

	for (i = 0; i < props->count_props; i++) {
		drmModePropertyPtr p;

		p = drmModeGetProperty(drm_fd, props->props[i]);
		if (p && strncmp(p->name, name, DRM_PROP_NAME_LEN) == 0) {
			prop_id = p->prop_id;
			drmModeFreeProperty(p);
			break;
		}
		if (p)
			drmModeFreeProperty(p);
	}

	drmModeFreeObjectProperties(props);
	return prop_id;
}

/**
 * _open_drm_device - Open DRM device node
 * @drm_node: Device path (NULL to use default)
 *
 * Return: DRM fd on success, negative errno on failure.
 */
static int _open_drm_device(const char *drm_node)
{
	const char *node = drm_node ? drm_node : MPP_DISP_DEFAULT_DRM_NODE;
	int fd;
	int ret;

	fd = open(node, O_RDWR | O_CLOEXEC);
	if (fd < 0) {
		DISP_ERR("Failed to open DRM device '%s': %s\n",
			node, strerror(errno));
		return -errno;
	}

	ret = drmSetClientCap(fd, DRM_CLIENT_CAP_ATOMIC, 1);
	if (ret < 0) {
		DISP_ERR("Failed to enable atomic modesetting on '%s': %s\n",
			node, strerror(-ret));
		close(fd);
		return ret;
	}

	return fd;
}

/**
 * _init_drm_resources - Initialize DRM resources (DIRECT mode only)
 * @dev:      Device being initialized
 * @drm_node: DRM device node path
 *
 * Opens DRM device, gets resources, populates crtc_ids[].
 * On failure, cleans up its own allocations.
 *
 * Return: 0 on success, negative errno on failure.
 */
static int _init_drm_resources(struct mpp_disp_device *dev, const char *drm_node)
{
	int fd;

	fd = _open_drm_device(drm_node);
	if (fd < 0)
		return fd;

	dev->drm_fd = fd;
	dev->resources = drmModeGetResources(fd);
	if (!dev->resources) {
		DISP_ERR("Failed to get DRM resources\n");
		close(fd);
		dev->drm_fd = -1;
		return -ENODEV;
	}

	/* Populate CRTC list from DRM resources */
	dev->num_crtcs = dev->resources->count_crtcs;
	if (dev->num_crtcs > MPP_DISP_MAX_CRTCS)
		dev->num_crtcs = MPP_DISP_MAX_CRTCS;
	for (int i = 0; i < dev->num_crtcs; i++)
		dev->crtc_ids[i] = dev->resources->crtcs[i];

	return 0;
}

/*
 * Screen size probing
 *
 * The CRTC's active mode is what is on screen right now.  Before anything
 * has been modeset, fall back to the preferred mode of the connected
 * connector bound to that CRTC, then pair leftover connectors by index.
 */
static bool _crtc_active_size(int fd, uint32_t crtc_id, struct mpp_size *size)
{
	drmModeCrtc *crtc = drmModeGetCrtc(fd, crtc_id);
	bool found = false;

	if (!crtc)
		return false;

	if (crtc->mode_valid && crtc->mode.hdisplay && crtc->mode.vdisplay) {
		size->width  = crtc->mode.hdisplay;
		size->height = crtc->mode.vdisplay;
		found = true;
	}
	drmModeFreeCrtc(crtc);

	return found;
}

static bool _connector_preferred_size(drmModeConnector *conn,
				      struct mpp_size *size)
{
	if (conn->connection != DRM_MODE_CONNECTED || conn->count_modes <= 0)
		return false;

	size->width  = conn->modes[0].hdisplay;
	size->height = conn->modes[0].vdisplay;
	return true;
}

static drmModeEncoder *_connector_encoder(int fd, const drmModeConnector *conn)
{
	if (!conn->encoder_id)
		return NULL;

	return drmModeGetEncoder(fd, conn->encoder_id);
}

int mpp_disp_probe_crtc_sizes(int drm_fd, drmModeRes *res,
			      struct mpp_size *sizes, int max)
{
	bool *claimed;
	int n, i, c;

	if (!res || !sizes || max <= 0)
		return -EINVAL;

	n = res->count_crtcs < max ? res->count_crtcs : max;
	memset(sizes, 0, n * sizeof(*sizes));

	for (i = 0; i < n; i++)
		_crtc_active_size(drm_fd, res->crtcs[i], &sizes[i]);

	claimed = calloc(res->count_connectors, sizeof(*claimed));
	if (!claimed)
		goto out;

	/* Prefer the connector already bound to this CRTC */
	for (i = 0; i < n; i++) {
		if (sizes[i].width)
			continue;

		for (c = 0; c < res->count_connectors; c++) {
			drmModeConnector *conn;
			drmModeEncoder *enc;
			struct mpp_size sz;

			if (claimed[c])
				continue;

			conn = drmModeGetConnector(drm_fd, res->connectors[c]);
			if (!conn)
				continue;
			if (!_connector_preferred_size(conn, &sz)) {
				drmModeFreeConnector(conn);
				continue;
			}

			enc = _connector_encoder(drm_fd, conn);
			if (enc && enc->crtc_id == res->crtcs[i]) {
				sizes[i] = sz;
				claimed[c] = true;
			}
			drmModeFreeEncoder(enc);
			drmModeFreeConnector(conn);

			if (sizes[i].width)
				break;
		}
	}

	/* Best effort: pair the remaining CRTCs with unclaimed connectors */
	for (i = 0, c = 0; i < n; i++) {
		if (sizes[i].width)
			continue;

		for (; c < res->count_connectors; c++) {
			drmModeConnector *conn;
			drmModeEncoder *enc;
			struct mpp_size sz;
			bool allowed;

			if (claimed[c])
				continue;

			conn = drmModeGetConnector(drm_fd, res->connectors[c]);
			if (!conn)
				continue;
			if (!_connector_preferred_size(conn, &sz)) {
				drmModeFreeConnector(conn);
				continue;
			}

			enc = _connector_encoder(drm_fd, conn);
			allowed = !enc || (enc->possible_crtcs & (1u << i));
			drmModeFreeEncoder(enc);
			drmModeFreeConnector(conn);

			if (!allowed)
				continue;

			sizes[i] = sz;
			claimed[c++] = true;
			break;
		}
	}

	free(claimed);

out:
	for (i = 0; i < n; i++)
		DISP_INFO("CRTC[%d]: id=%u, %dx%d\n", i, res->crtcs[i],
			  sizes[i].width, sizes[i].height);

	return n;
}

/**
 * _destroy_drm_resources - Cleanup DRM resources allocated by _init_drm_resources
 * @dev: Device with DRM resources to clean up
 */
static void _destroy_drm_resources(struct mpp_disp_device *dev)
{
	if (!dev)
		return;

	if (dev->resources) {
		drmModeFreeResources(dev->resources);
		dev->resources = NULL;
	}

	if (dev->drm_fd >= 0) {
		close(dev->drm_fd);
		dev->drm_fd = -1;
	}
}

/**
 * _destroy_fb_cache - Cleanup framebuffer cache
 * @dev: Device with fb_list to clean up
 *
 * Must be called before close(drm_fd) if cache has entries.
 */
static void _destroy_fb_cache(struct mpp_disp_device *dev)
{
	if (!dev)
		return;

	util_fb_cache_destroy(dev->drm_fd, &dev->fb_list);
}

/**
 * _setup_commit_mode - Determine commit mode and initialize executor
 * @dev:  Device being initialized
 * @path: Resource path (NULL/DrmNode/SocketPath)
 *
 * Mode detection:
 *   - path == NULL:               auto (check socket existence)
 *   - path starts with /dev/dri/: DIRECT mode
 *   - otherwise:                  IPC mode (path is socket)
 *
 * Return: 0 on success, negative errno on failure.
 */
static int _setup_commit_mode(struct mpp_disp_device *dev, const char *path)
{
	const char *exec_config;

	if (!path) {
		/* Auto-detect: check if server socket exists */
		if (access(MPP_DISP_DEFAULT_SOCK_PATH, F_OK) == 0) {
			dev->commit_mode = MPP_DISP_COMMIT_IPC;
			dev->executor = (struct commit_executor *)&ipc_executor;
			exec_config = MPP_DISP_DEFAULT_SOCK_PATH;
		} else {
			dev->commit_mode = MPP_DISP_COMMIT_DIRECT;
			dev->executor = (struct commit_executor *)&direct_executor;
			exec_config = NULL;
		}
	} else if (strncmp(path, "/dev/dri/", 9) == 0) {
		/* Explicit DRM node path → DIRECT mode */
		dev->commit_mode = MPP_DISP_COMMIT_DIRECT;
		dev->executor = (struct commit_executor *)&direct_executor;
		exec_config = NULL;
	} else {
		/* Other path → IPC mode (socket path) */
		dev->commit_mode = MPP_DISP_COMMIT_IPC;
		dev->executor = (struct commit_executor *)&ipc_executor;
		exec_config = path;
	}

	DISP_INFO("Commit mode: %s\n",
		 dev->commit_mode == MPP_DISP_COMMIT_DIRECT ? "DIRECT" : "IPC");

	if (!dev->executor->init)
		return 0;

	return dev->executor->init(dev, exec_config);
}

/**
 * _free_plane_res - Release the resident drmModePlane objects
 * @dev: Device whose plane_res array is dropped
 */
static void _free_plane_res(struct mpp_disp_device *dev)
{
	int i;

	if (!dev->plane_res)
		return;

	for (i = 0; i < dev->num_planes; i++) {
		if (dev->plane_res[i])
			drmModeFreePlane(dev->plane_res[i]);
	}
	free(dev->plane_res);
	dev->plane_res = NULL;
}

/**
 * _probe_planes - Query DRM plane resources (DIRECT mode)
 * @dev: Device with drm_fd and resources already initialized
 *
 * Allocates dev->planes and dev->plane_res, queries DRM for plane metadata,
 * then calls _probe_plane_props.
 *
 * The drmModePlane objects stay resident: plane_info holds pointers into
 * their format lists.
 *
 * On failure the function cleans up its own allocations; the caller
 * does not need to free plane-related resources.
 *
 * Return: 0 on success, negative errno on failure.
 */
static int _probe_planes(struct mpp_disp_device *dev)
{
	drmModePlaneRes *plane_resources;
	int i;

	plane_resources = drmModeGetPlaneResources(dev->drm_fd);
	if (!plane_resources) {
		DISP_ERR("Failed to get plane resources\n");
		return -ENODEV;
	}

	dev->num_planes = plane_resources->count_planes;
	if (dev->num_planes == 0) {
		DISP_ERR("No planes found\n");
		drmModeFreePlaneResources(plane_resources);
		return -ENODEV;
	}

	dev->planes = calloc(dev->num_planes, sizeof(struct mpp_disp_plane_info));
	dev->plane_res = calloc(dev->num_planes, sizeof(drmModePlane *));
	if (!dev->planes || !dev->plane_res) {
		DISP_ERR("Failed to allocate planes array\n");
		free(dev->planes);
		dev->planes = NULL;
		_free_plane_res(dev);
		drmModeFreePlaneResources(plane_resources);
		return -ENOMEM;
	}

	for (i = 0; i < dev->num_planes; i++) {
		drmModePlane *plane;

		dev->planes[i].plane_id = plane_resources->planes[i];
		plane = drmModeGetPlane(dev->drm_fd, dev->planes[i].plane_id);
		if (plane) {
			dev->planes[i].possible_crtcs = plane->possible_crtcs;
			dev->planes[i].formats = plane->formats;
			dev->planes[i].nr_formats = plane->count_formats;
			dev->plane_res[i] = plane;
		} else {
			DISP_WARN("Failed to get plane %u info, skipping\n",
				dev->planes[i].plane_id);
		}
	}

	drmModeFreePlaneResources(plane_resources);

	i = _probe_plane_props(dev);
	if (i < 0) {
		free(dev->planes);
		dev->planes = NULL;
		_free_plane_res(dev);
		return i;
	}

	DISP_INFO("Device: drm_fd=%d, planes=%d, crtc_count=%d\n",
	       dev->drm_fd, dev->num_planes,
	       dev->resources->count_crtcs);
	for (i = 0; i < dev->num_planes; i++) {
		DISP_INFO("  Plane[%d]: id=%u, possible_crtcs=0x%x"
		       ", layer_id=%u, rect_zpos=%d\n",
		       i, dev->planes[i].plane_id,
		       dev->planes[i].possible_crtcs,
		       dev->planes[i].layer_id,
		       dev->planes[i].rect_zpos);
	}

	DISP_INFO("display device created: %d planes detected\n", dev->num_planes);
	return 0;
}

/**
 * mpp_disp_device_create - Create a display device
 * @path: Resource path (NULL for auto-detect)
 *   - NULL:                  Auto-detect mode (check socket existence)
 *   - "/dev/dri/cardN":      Direct mode, path is DRM device node
 *   - "/tmp/server.sock":    IPC mode, path is Unix socket path
 *
 * DRM device selection:
 *   - Direct mode: @path argument (fallback to MPP_DISP_DEFAULT_DRM_NODE)
 *   - IPC mode:    Client does not open DRM (server owns DRM fd)
 *
 * Return: Device handle on success, NULL on failure.
 */
struct mpp_disp_device *mpp_disp_device_create(const char *path)
{
	struct mpp_disp_device *dev;
	int ret;

	dev = calloc(1, sizeof(*dev));
	if (!dev) {
		DISP_ERR("Failed to allocate device structure\n");
		return NULL;
	}

	dev->drm_fd = -1;
	dev->ipc_sock = -1;
	dev->shm_fd = -1;
	for (int i = 0; i < MPP_DISP_MAX_CRTCS; i++)
		dev->commit_eventfds[i] = -1;
	mpp_list_init(&dev->fb_list);

	/* Step 1: Determine mode + executor init */
	ret = _setup_commit_mode(dev, path);
	if (ret < 0)
		goto err_executor;

	/* Step 2: Async state */
	ret = mpp_disp_async_init(dev);
	if (ret < 0)
		goto err_executor;

	/* Step 3: Mode-specific runtime init */
	if (dev->commit_mode == MPP_DISP_COMMIT_DIRECT) {
		const char *drm_node = path ? path : MPP_DISP_DEFAULT_DRM_NODE;

		ret = _init_drm_resources(dev, drm_node);
		if (ret < 0)
			goto err_async;

		/* Take DRM master once, instead of on every commit */
		if (drmSetMaster(dev->drm_fd) < 0)
			DISP_WARN("drmSetMaster failed: %s\n", strerror(errno));

		ret = mpp_disp_probe_crtc_sizes(dev->drm_fd, dev->resources,
						dev->crtc_sizes, dev->num_crtcs);
		if (ret < 0)
			DISP_WARN("Failed to probe CRTC sizes: %d\n", ret);

		ret = _probe_planes(dev);
		if (ret < 0)
			goto err_drm;
	} else {
		ret = mpp_disp_client_register(dev);
		if (ret < 0)
			goto err_async;
	}

	DISP_INFO("Device created: mode=%d, drm_fd=%d, crtcs=%d\n",
		 dev->commit_mode, dev->drm_fd, dev->num_crtcs);
	return dev;

err_drm:
	free(dev->prop_cache);
	free(dev->planes);
	_destroy_fb_cache(dev);
	_destroy_drm_resources(dev);

err_async:
	mpp_disp_async_cleanup(dev);

err_executor:
	if (dev->executor && dev->executor->destroy)
		dev->executor->destroy(dev);
	_destroy_fb_cache(dev);
	free(dev);
	return NULL;
}

void mpp_disp_device_destroy(struct mpp_disp_device *dev)
{
	DISP_INFO("Destroying device: drm_fd=%d, outputs=%d, mode=%d\n",
		dev->drm_fd, dev->num_outputs, dev->commit_mode);

	/* Tear down async state: wait for in-flight, stop thread, destroy mutex */
	mpp_disp_async_cleanup(dev);

	if (dev->commit_mode == MPP_DISP_COMMIT_IPC) {
		mpp_disp_client_unregister(dev);
		for (int i = 0; i < MPP_DISP_MAX_CRTCS; i++) {
			if (dev->commit_eventfds[i] >= 0) {
				close(dev->commit_eventfds[i]);
				dev->commit_eventfds[i] = -1;
			}
		}
	}

	if (dev->executor && dev->executor->destroy)
		dev->executor->destroy(dev);

	for (int i = 0; i < dev->num_outputs; i++) {
		struct mpp_disp_output *out = dev->outputs[i];

		if (!out)
			continue;

		DISP_INFO("  Destroying output[%d]: crtc_id=%u, layers=%d\n",
		       i, out->crtc_id, out->num_layers);

		while (out->num_layers > 0)
			mpp_disp_layer_destroy(out->layers[0]);

		free(out->layers);
		free(out);
	}
	free(dev->outputs);

	/* DIRECT-only cleanup */
	if (dev->commit_mode == MPP_DISP_COMMIT_DIRECT) {
		free(dev->prop_cache);
		free(dev->planes);
		_free_plane_res(dev);
		_destroy_drm_resources(dev);
	}

	_destroy_fb_cache(dev);
	free(dev);
}

/**
 * mpp_disp_device_get_crtc_id - Get a CRTC id allowed by a possible_crtcs mask
 * @dev: Device object
 * @possible_crtcs: DRM CRTC bitmask; bit N refers to CRTC index N
 * @id: [out] Selected CRTC id
 *
 * MPP_DISP_FIRST_CRTC (-1) arrives here as 0xffffffff, so index 0 matches
 * first -- the same rule mpp_disp_output_create() applies.
 *
 * Return: 0 on success, -EINVAL on bad arguments, -ENOENT if no CRTC of
 *         this device matches @possible_crtcs.
 */
int mpp_disp_device_get_crtc_id(struct mpp_disp_device *dev,
				uint32_t possible_crtcs, uint32_t *id)
{
	int i;

	if (!dev || !id)
		return -EINVAL;

	for (i = 0; i < dev->num_crtcs; i++) {
		if (possible_crtcs & (1u << i)) {
			*id = dev->crtc_ids[i];
			return 0;
		}
	}

	return -ENOENT;
}
