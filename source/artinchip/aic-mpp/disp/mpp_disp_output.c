/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#include "mpp_disp_internal.h"
#include "planner/mpp_disp_planner.h"

/**
 * mpp_disp_output_create - Create an output bound to a CRTC
 * @dev:     Device that owns this output
 * @crtc_id: CRTC ID to bind to (use MPP_DISP_FIRST_CRTC for first available)
 *
 * Allocates an output, creates a planner (Direct mode only), initialises
 * an empty layer array, and registers the output with the device.
 *
 * Return: output pointer on success, NULL on failure.
 */
struct mpp_disp_output *mpp_disp_output_create(struct mpp_disp_device *dev,
					    uint32_t crtc_id)
{
	struct mpp_disp_output *output;
	struct mpp_disp_output **tmp;
	int i;

	if (!dev) {
		DISP_ERR("Invalid device\n");
		return NULL;
	}

	/* If crtc_id is MPP_DISP_FIRST_CRTC, use first available CRTC */
	if (crtc_id == (uint32_t)MPP_DISP_FIRST_CRTC) {
		if (dev->num_crtcs == 0) {
			DISP_ERR("No CRTC available\n");
			return NULL;
		}
		crtc_id = dev->crtc_ids[0];
	}

	/* Find CRTC index in crtc_ids array */
	for (i = 0; i < dev->num_crtcs; i++) {
		if (dev->crtc_ids[i] == crtc_id)
			break;
	}

	if (i >= dev->num_crtcs) {
		DISP_ERR("CRTC %u not found\n", crtc_id);
		return NULL;
	}

	/* One output per CRTC: per-output in-flight slots are keyed by index */
	for (int j = 0; j < dev->num_outputs; j++) {
		if (dev->outputs[j] && dev->outputs[j]->crtc_index == i) {
			DISP_ERR("Output for CRTC %u already exists\n", crtc_id);
			return NULL;
		}
	}

	output = calloc(1, sizeof(*output));
	if (!output) {
		DISP_ERR("Failed to allocate output structure\n");
		return NULL;
	}

	output->device = dev;
	output->crtc_id = crtc_id;
	output->crtc_index = i;

	/* Create planner (DIRECT mode only, server handles planning in IPC mode) */
	if (dev->commit_mode != MPP_DISP_COMMIT_IPC) {
		output->planner = mpp_disp_planner_create(dev->planes, dev->num_planes,
							 output->crtc_index);
		if (!output->planner) {
			DISP_ERR("Failed to create planner\n");
			free(output);
			return NULL;
		}
	} else {
		output->planner = NULL;
	}

	/* Initialize layer array */
	output->max_layers = MPP_DISP_MAX_LAYERS_PER_OUTPUT;
	output->layers = calloc(output->max_layers,
				sizeof(struct mpp_disp_layer *));
	if (!output->layers) {
		DISP_ERR("Failed to allocate layers array\n");
		free(output);
		return NULL;
	}

	/* Add to device's output list */
	tmp = realloc(dev->outputs,
		      (dev->num_outputs + 1) * sizeof(*dev->outputs));
	if (!tmp) {
		DISP_ERR("Failed to add output to device list\n");
		free(output->layers);
		free(output);
		return NULL;
	}
	dev->outputs = tmp;
	dev->outputs[dev->num_outputs] = output;
	dev->num_outputs++;

	DISP_INFO("Output created: crtc_id=%u, crtc_index=%d\n",
	       output->crtc_id, output->crtc_index);

	return output;
}

/**
 * mpp_disp_output_destroy - Destroy an output and release its resources
 * @output: Output to destroy
 *
 * Removes the output from the device's list, destroys its planner,
 * frees the layer array, and releases the output memory.
 *
 * Note: Caller must destroy all layers before destroying the output.
 * Safe to call with NULL (no-op).
 */
void mpp_disp_output_destroy(struct mpp_disp_output *output)
{
	struct mpp_disp_device *dev;
	int i;

	if (!output || !output->device)
		return;

	DISP_INFO("Destroying output: crtc_id=%u, layers=%d\n",
	       output->crtc_id, output->num_layers);

	dev = output->device;

	/* Remove from device's output list */
	for (i = 0; i < dev->num_outputs; i++) {
		if (dev->outputs[i] == output) {
			/* Shift subsequent elements */
			for (int j = i; j < dev->num_outputs - 1; j++)
				dev->outputs[j] = dev->outputs[j + 1];
			dev->num_outputs--;
			break;
		}
	}

	/* Destroy planner before freeing output */
	if (output->planner) {
		mpp_disp_planner_destroy(output->planner);
		output->planner = NULL;
	}

	/* Note: layers should be destroyed by caller before destroying output */
	free(output->layers);
	free(output);
}

/**
 * mpp_disp_output_get_screen_size - Get the resolution of this output's screen
 * @output: Output object
 * @size:   [out] Screen width and height in pixels
 *
 * Return: 0 on success; -EINVAL on bad arguments; -ENODATA when the mode
 *         could not be determined (@size is then zeroed).
 */
int mpp_disp_output_get_screen_size(struct mpp_disp_output *output,
				    struct mpp_size *size)
{
	struct mpp_disp_device *dev;
	struct mpp_size cached;

	if (!output || !size)
		return -EINVAL;

	memset(size, 0, sizeof(*size));

	dev = output->device;
	if (!dev || output->crtc_index < 0 ||
	    output->crtc_index >= dev->num_crtcs)
		return -ENODATA;

	/* output_create() falls back to index 0 for an unknown crtc_id */
	if (dev->crtc_ids[output->crtc_index] != output->crtc_id)
		return -ENODATA;

	cached = dev->crtc_sizes[output->crtc_index];
	if (cached.width <= 0 || cached.height <= 0)
		return -ENODATA;

	*size = cached;
	return 0;
}

/**
 * mpp_disp_output_swap_state - Promote pending state to committed for all layers
 * @output: Output whose layers to update
 *
 * Copies pending → committed for each enabled layer, then clears
 * fb_changed.  Called after a successful DRM atomic commit.
 */
void mpp_disp_output_swap_state(struct mpp_disp_output *output)
{
	for (int i = 0; i < output->num_layers; i++) {
		struct mpp_disp_layer *l = output->layers[i];

		if (!l || !mpp_disp_layer_is_enabled(l))
			continue;
		l->committed = l->pending;
		l->fb_changed = false;
	}
}
