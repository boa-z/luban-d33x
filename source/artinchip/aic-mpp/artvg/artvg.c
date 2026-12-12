/*
 * Copyright (c) 2026, ArtInChip Technology Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  zequan liang <zequan.liang@artinchip.com>
 */


#include "artvg_context.h"
#include <errno.h>

static const artvg_version_spec_t artvg_version_specs[] = {
    {ARTVG_VERSION_ID_1_0, 0, ARTVG_RASTER_MAX},
    {ARTVG_VERSION_ID_1_1, ARTVG_CAP_ALL, ARTVG_RASTER_MAX},
};

static void load_version_capabilities(artvg_t *vg)
{
    uint32_t ver = vg->chip_version;

    vg->caps = 0;
    vg->raster_max = artvg_version_specs[0].raster_max;
    for (int i = ARRAY_SIZE(artvg_version_specs) - 1; i >= 0; i--) {
        if (artvg_version_specs[i].version <= ver) {
            vg->caps = artvg_version_specs[i].caps;
            vg->raster_max = artvg_version_specs[i].raster_max;
            break;
        }
    }
    vg->vector_max = ARTVG_VECTOR_MAX_SIZE;
}

artvg_error_t artvg_validate_request(artvg_t *vg,
                                     const artvg_surface_spec_t *surfaces, int nsurfaces,
                                     const artvg_ctrl_t *ctrl, int vector_draw)
{
    uint32_t max_size;

    if (!vg || !surfaces || nsurfaces <= 0) {
        return ARTVG_INVALID_PARAM;
    }

    max_size = vector_draw ? vg->vector_max : vg->raster_max;

    for (int i = 0; i < nsurfaces; i++) {
        if (surfaces[i].format == MPP_FMT_A4 && !(vg->caps & ARTVG_CAP_A4_FORMAT)) {
            artvg_log_err("MPP_FMT_A4 not supported on VG1.00\n");
            return ARTVG_NOT_SUPPORTED;
        }
        if (surfaces[i].width > max_size || surfaces[i].height > max_size) {
            artvg_log_err("Exceeds maximum supported resolution: %ux%u\n", max_size, max_size);
            return ARTVG_NOT_SUPPORTED;
        }
    }

    if (ctrl) {
        if (ctrl->filter.mode != ARTVG_FILTER_MODE_OFF && !(vg->caps & ARTVG_CAP_IMAGE_FILTER)) {
            artvg_log_err("Image filter not supported on VG1.00\n");
            return ARTVG_NOT_SUPPORTED;
        }
        if (ctrl->threshold.enable && !(vg->caps & ARTVG_CAP_THRESHOLD)) {
            artvg_log_err("Threshold not supported on VG1.00\n");
            return ARTVG_NOT_SUPPORTED;
        }
        if (ctrl->pixel_op >= ARTVG_PIXEL_OP_AND && !(vg->caps & ARTVG_CAP_LOGICAL_BLEND)) {
            artvg_log_err("Logical pixel op not supported on VG1.00\n");
            return ARTVG_NOT_SUPPORTED;
        }
    }

    return ARTVG_SUCCESS;
}

static const uint32_t yuv2rgb_bt601[CSC_COEFFS_NUM] = {
    0x04a8, 0x0000, 0x0662, 0x3212,
    0x04a8, 0x1e70, 0x1cc0, 0x087a,
    0x04a8, 0x0811, 0x0000, 0x2eb4};

static const uint32_t yuv2rgb_bt709[CSC_COEFFS_NUM] = {
    0x04a8, 0x0000, 0x0722, 0x3093,
    0x04a8, 0x1f27, 0x1ddf, 0x04ce,
    0x04a8, 0x0873, 0x0000, 0x2df2};

static const uint32_t yuv2rgb_bt601_full[CSC_COEFFS_NUM] = {
    0x0400, 0x0000, 0x059c, 0x34ca,
    0x0400, 0x1ea1, 0x1d26, 0x0877,
    0x0400, 0x0717, 0x0000, 0x31d4};

static const uint32_t yuv2rgb_bt709_full[CSC_COEFFS_NUM] = {
    0x0400, 0x0000, 0x064d, 0x3368,
    0x0400, 0x1f41, 0x1e22, 0x053e,
    0x0400, 0x076c, 0x0000, 0x3129};

typedef struct {
    int8_t coeff[3][3];
    uint8_t shift_bit;
    uint8_t abs_enable;
} filter_template_t;

static const filter_template_t filter_templates[] = {
    /*
     * Standard mean kernel H = 1/9 * [1 1 1; 1 1 1; 1 1 1] is not used
     * because hardware only supports power-of-2 shift for division:
     *   shift=3 → Σ/8,  error = +12.5% (too bright)
     *   shift=4 → Σ/16, error = -43.8% (too dark)
     * Weighted mean kernel below achieves Σ/64 with sum=63,
     * error = -1.6%, and the center-weighted distribution preserves
     * more detail than a uniform kernel.
     */
    [ARTVG_FILTER_MODE_MEAN - ARTVG_FILTER_MODE_MEAN] = {
        {{7, 7, 7}, {7, 8, 7}, {7, 7, 7}}, 6, 0
    },
    [ARTVG_FILTER_MODE_GAUSSIAN - ARTVG_FILTER_MODE_MEAN] = {
        {{1, 2, 1}, {2, 4, 2}, {1, 2, 1}}, 4, 0
    },
    [ARTVG_FILTER_MODE_SOBEL_X - ARTVG_FILTER_MODE_MEAN] = {
        {{-1, 0, 1}, {-2, 0, 2}, {-1, 0, 1}}, 0, 1
    },
    [ARTVG_FILTER_MODE_SOBEL_Y - ARTVG_FILTER_MODE_MEAN] = {
        {{-1, -2, -1}, {0, 0, 0}, {1, 2, 1}}, 0, 1
    },
    [ARTVG_FILTER_MODE_SCHARR_X - ARTVG_FILTER_MODE_MEAN] = {
        {{-3, 0, 3}, {-10, 0, 10}, {-3, 0, 3}}, 0, 1
    },
    [ARTVG_FILTER_MODE_SCHARR_Y - ARTVG_FILTER_MODE_MEAN] = {
        {{-3, -10, -3}, {0, 0, 0}, {3, 10, 3}}, 0, 1
    },
    [ARTVG_FILTER_MODE_LAPLACIAN - ARTVG_FILTER_MODE_MEAN] = {
        {{0, -1, 0}, {-1, 4, -1}, {0, -1, 0}}, 0, 0
    },
    [ARTVG_FILTER_MODE_SHARPEN - ARTVG_FILTER_MODE_MEAN] = {
        {{0, -1, 0}, {-1, 5, -1}, {0, -1, 0}}, 0, 0
    },
};

/* ==================== Slot management for multi-threading ==================== */
static void release_slot(artvg_t *vg, struct cmd_slot *slot);

/* ====================  Format and color space processing ==================== */
static uint8_t map_pixel_format_to_hw(enum mpp_pixel_format format);
static uint8_t convert_color_space_mode(uint8_t flag);

/* ====================  Blending and Alpha processing ==================== */
static uint8_t get_blend_mode_value(artvg_pixel_op_t pixel_op);
static void get_blending_factors(artvg_alpha_blend_t blend_mode, uint8_t *src_factor_mode, uint8_t *dst_factor_mode);

/* ====================  Helper functions ==================== */
static artvg_error_t get_phy_addr(artvg_t *vg, struct mpp_buf *buffer, uint32_t phy_addr[]);
static artvg_error_t get_crop_phy_addr(struct mpp_buf *buffer, uint32_t addr[], const struct mpp_rect *crop);
static void calculate_stride_value(enum mpp_pixel_format fmt, uint32_t input_width, uint32_t stride[]);
static void calculate_height_value(enum mpp_pixel_format fmt, uint32_t input_height, uint32_t height[]);
static void clean_up_fd_map_list(artvg_t *vg);
static void update_bounding_box(struct mpp_rect *box, artvg_point_t *point);
static int calculate_gradient_offset_and_step(float x1, float y1, float x2, float y2,
                                        int32_t *offset, int32_t *h_step, int32_t *v_step);
static void generate_gradient_color_lut(artvg_gradient_t *grad,
                                   uint32_t *lut, uint32_t lut_size);

artvg_t *artvg_create(void)
{
    artvg_t *vg = artvg_os_malloc(sizeof(artvg_t));
    if (vg == NULL) {
        artvg_log_err("malloc artvg handle failed\n");
        return NULL;
    }
    memset(vg, 0, sizeof(artvg_t));

    mpp_list_init(&vg->free_list);
    mpp_list_init(&vg->used_list);

    vg->os = artvg_os_ctx_create();
    if (vg->os == NULL) {
        artvg_log_err("create artvg os failed\n");
        goto create_failed;
    }

    if (artvg_os_dma_dev_open(vg->os) != 0) {
        artvg_log_err("open dma device failed\n");
        goto create_failed;
    }

    vg->drv = artvg_drv_open();
    if (vg->drv == NULL) {
        artvg_log_err("open artvg driver failed\n");
        goto create_failed;
    }

    artvg_version_t ver = {0};
    if (artvg_drv_command(vg->drv, ARTVG_COMMAND_VERSION, &ver) == 0) {
        vg->chip_version = ver.version;
    } else {
        vg->chip_version = 0;
    }
    artvg_log_debug("chip version: 0x%03x\n", vg->chip_version);

    load_version_capabilities(vg);

    for (int i = 0; i < ARTVG_CMD_SLOT_COUNT; i++) {
        struct cmd_slot *slot = artvg_os_malloc(sizeof(struct cmd_slot));
        if (!slot) {
            artvg_log_err("malloc slot %d failed\n", i);
            goto create_failed;
        }
        memset(slot, 0, sizeof(struct cmd_slot));
        slot->batch_id = 0;

        slot->cmd_buf = artvg_os_malloc(ARTVG_CMD_SLOT_SIZE);
        if (!slot->cmd_buf) {
            artvg_log_err("malloc slot %d cmd buf failed\n", i);
            artvg_os_free(slot);
            goto create_failed;
        }
        mpp_list_add_tail(&slot->list, &vg->free_list);
    }

    mpp_list_init(&vg->fd_map_list);

    artvg_log_debug("artvg open with %d pre-allocated slots (%d bytes each)\n",
                    ARTVG_CMD_SLOT_COUNT, ARTVG_CMD_SLOT_SIZE);

    return vg;
create_failed:
    if (vg) {
        struct cmd_slot *slot, *node;
        mpp_list_for_each_entry_safe(slot, node, &vg->free_list, list) {
            if (slot->cmd_buf) {
                artvg_os_free(slot->cmd_buf);
            }
            artvg_os_free(slot);
        }
        mpp_list_for_each_entry_safe(slot, node, &vg->used_list, list) {
            if (slot->cmd_buf) {
                artvg_os_free(slot->cmd_buf);
            }
            artvg_os_free(slot);
        }
        if (vg->os) {
            artvg_os_ctx_destroy(vg->os);
        }
        if (vg->drv) {
            artvg_drv_close(vg->drv);
        }
        artvg_os_free(vg);
    }
    return NULL;
}

artvg_error_t artvg_destroy(artvg_t *vg)
{
    struct cmd_slot *slot = NULL, *node = NULL;
    int ret = 0;

    if (!vg) {
        return ARTVG_INVALID_PARAM;
    }

    artvg_disable_edge_buffer_pool(vg);

    if (vg->use_vector_pool) {
        uint32_t total_size = vg->vector_pool_block_count * vg->vector_pool_block_size;
        if (vg->vector_pool_base_addr) {
            artvg_free_buffer_and_unmap(vg, &vg->vector_pool_dma,
                                        total_size, &vg->vector_pool_base_addr);
        }
        if (vg->vector_pool_nodes) {
            artvg_os_free(vg->vector_pool_nodes);
        }
        vg->use_vector_pool = false;
    }
    mpp_list_for_each_entry_safe(slot, node, &vg->free_list, list) {
        if (slot->cmd_buf) {
            artvg_os_free(slot->cmd_buf);
        }
        artvg_os_free(slot);
    }
    mpp_list_init(&vg->free_list);

    mpp_list_for_each_entry_safe(slot, node, &vg->used_list, list) {
        if (slot->cmd_buf) {
            artvg_os_free(slot->cmd_buf);
        }
        artvg_os_free(slot);
    }
    mpp_list_init(&vg->used_list);

    clean_up_fd_map_list(vg);

    artvg_os_ctx_destroy(vg->os);

    ret = artvg_drv_close(vg->drv);
    if (ret < 0) {
        artvg_log_err("close artvg driver failed\n");
        return ARTVG_GENERIC_IO;
    }

    artvg_os_free(vg);

    artvg_log_debug("artvg close\n");
    return ARTVG_SUCCESS;
}

artvg_error_t artvg_flush(artvg_t *vg)
{
    uint32_t batch_id;
    struct cmd_slot *slot = NULL;
    artvg_submit_t submit = {0};
    int ret = 0;

    if (!vg) {
        return ARTVG_INVALID_PARAM;
    }

    slot = acquire_slot_for_thread(vg);
    if (!slot) {
        artvg_log_err("Failed to acquire slot for flush\n");
        return ARTVG_OUT_OF_RESOURCES;
    }

    if (slot->cmd_count == 0) {
        return ARTVG_SUCCESS;
    }

    submit.cmd = (uint8_t *)slot->cmd_buf;
    submit.len = slot->cmd_count * sizeof(uint32_t);
    submit.flags = slot->flags;
    submit.edge_buffer_size = slot->edge_buffer_size;

    ret = artvg_drv_command(vg->drv, ARTVG_COMMAND_SUBMIT, &submit);
    if (ret != ARTVG_SUCCESS) {
        artvg_log_err("flush submit failed\n");
        slot->cmd_count = 0;
        slot->flags = 0;
        slot->edge_buffer_size = 0;
        return ARTVG_GENERIC_IO;
    }
    batch_id = submit.batch_id;
    artvg_log_debug("artvg flush done, batch_id=%d\n", batch_id);

    slot->cmd_count = 0;
    slot->batch_id = batch_id;
    slot->flags = 0;
    slot->edge_buffer_size = 0;

    return ARTVG_SUCCESS;
}

artvg_error_t artvg_wait_finish(artvg_t *vg)
{
    struct cmd_slot *slot = NULL;
    uint32_t batch_id = 0;

    if (!vg) {
        return ARTVG_INVALID_PARAM;
    }

    slot = acquire_slot_for_thread(vg);
    if (!slot) {
        artvg_log_err("Failed to acquire slot for wait\n");
        return ARTVG_OUT_OF_RESOURCES;
    }

    batch_id = slot->batch_id;
    release_slot(vg, slot);

    return artvg_wait_batch_finish(vg, batch_id);
}

struct mpp_buf *artvg_allocate(artvg_t *vg, int width, int height, enum mpp_pixel_format format)
{
    struct dma_buf_info dma_info[3] = {0};
    uint32_t allocated_planes = 0;
    uint32_t stride[3] = {0};
    uint32_t height_arr[3] = {0};
    uint32_t size[3] = {0};

    if (!vg || width <= 0 || height <= 0) {
        artvg_log_err("artvg_allocate: invalid parameters\n");
        return NULL;
    }

    /* A4 format requires 2-aligned */
    if (format == MPP_FMT_A4 && !(vg->caps & ARTVG_CAP_A4_FORMAT)) {
        artvg_log_err("artvg_allocate: A4 format not supported on VG1.00\n");
        return NULL;
    }

    if (format == MPP_FMT_A4 && (width & 1)) {
        artvg_log_err("artvg_allocate: A4 format requires even width, got %d\n", width);
        return NULL;
    }

    struct mpp_buf *buffer = (struct mpp_buf *)artvg_os_malloc(sizeof(struct mpp_buf));
    if (!buffer) {
        artvg_log_err("artvg_allocate: failed to allocate mpp_buf structure\n");
        return NULL;
    }

    memset(buffer, 0, sizeof(struct mpp_buf));
    buffer->size.width = width;
    buffer->size.height = height;
    buffer->format = format;
    buffer->fd[0] = buffer->fd[1] = buffer->fd[2] = -1;

    calculate_stride_value(buffer->format, buffer->size.width, stride);
    calculate_height_value(buffer->format, buffer->size.height, height_arr);

    for (int i = 0; i < 3; i++) {
        buffer->stride[i] = stride[i];
        size[i] = stride[i] * height_arr[i];
        if (size[i] == 0) {
            break;
        }

        if (artvg_os_dma_buf_alloc(vg->os, size[i], &dma_info[allocated_planes]) != 0) {
            goto allocate_err;
        }

        if (dma_info[i].fd >= 0) {
            buffer->buf_type = MPP_DMA_BUF_FD;
            buffer->fd[i] = dma_info[i].fd;
        } else {
            buffer->buf_type = MPP_PHY_ADDR;
            buffer->phy_addr[i] = dma_info[i].phy_addr;
        }
        allocated_planes++;
    }

    if (buffer->buf_type == MPP_DMA_BUF_FD &&
        artvg_add_dma_buf(vg, buffer) != ARTVG_SUCCESS) {
        artvg_log_err("map dma buffer failed\n");
        goto allocate_err;
    }

    artvg_log_debug("artvg_allocate: size %d, stride %d, height %d, format %d, buf_type %d\n",
                    buffer->size.width, buffer->stride[0], buffer->size.height, buffer->format, buffer->buf_type);
    return buffer;

allocate_err:
    for (int i = 0; i < allocated_planes; i++) {
        artvg_os_dma_buf_release(vg->os, &dma_info[i]);
    }

    artvg_os_free(buffer);
    return NULL;
}

artvg_error_t artvg_free(artvg_t *vg, struct mpp_buf *buffer)
{
    if (!vg || !buffer) {
        return ARTVG_INVALID_PARAM;
    }

    artvg_log_debug("artvg_free: size %d, stride %d, height %d, format %d, buf_type %d\n",
                    buffer->size.width, buffer->stride[0], buffer->size.height, buffer->format, buffer->buf_type);

    if (buffer->buf_type == MPP_DMA_BUF_FD) {
        if (artvg_remove_dma_buf(vg, buffer) != ARTVG_SUCCESS)
            artvg_log_warn("artvg_free: remove dma buffer failed\n");
    }

    struct dma_buf_info dma_info = {0};
    for (int i = 0; i < 3; i++) {
        if (buffer->fd[i] >= 0 || buffer->phy_addr[i] != 0) {
            dma_info.fd = buffer->fd[i];
            dma_info.phy_addr = buffer->phy_addr[i];
            if (artvg_os_dma_buf_release(vg->os, &dma_info) != 0) {
                artvg_log_warn("free dma buffer fd %d failed\n", (int)buffer->fd[i]);
            }
        }
    }

    artvg_os_free(buffer);
    return ARTVG_SUCCESS;
}

artvg_error_t artvg_clear(artvg_t *vg, struct mpp_buf *dst, uint32_t color)
{
    if (!vg || !dst) {
        return ARTVG_INVALID_PARAM;
    }

    artvg_ctrl_t ctrl = {0};
    artvg_gradient_t gradient = {0};
    gradient.count = 1;
    gradient.colors[0] = color;
    return artvg_fill_gradient(vg, dst, &ctrl, &gradient);
}

artvg_error_t artvg_fill_gradient(artvg_t *vg,
                                         struct mpp_buf *dst,
                                         artvg_ctrl_t *ctrl,
                                         artvg_gradient_t *gradient)
{
    return artvg_fill_gradient2(vg, dst, dst, ctrl, gradient);
}

artvg_error_t artvg_fill_gradient2(artvg_t *vg,
                                         struct mpp_buf *dst,
                                         struct mpp_buf *output,
                                         artvg_ctrl_t *ctrl,
                                         artvg_gradient_t *gradient)
{
    if (!vg || !dst || !output) {
        return ARTVG_INVALID_PARAM;
    }

    artvg_ctrl_t ctl_default = {0};
    artvg_gradient_t gradient_default = {0};
    artvg_error_t error = ARTVG_SUCCESS;

    gradient_default.count = 1;
    gradient_default.colors[0] = 0;

    gradient = gradient == NULL ? &gradient_default : gradient;
    ctrl = ctrl == NULL ? &ctl_default : ctrl;

    artvg_surface_spec_t surfaces[] = {
        {dst->format, dst->size.width, dst->size.height},
        {output->format, output->size.width, output->size.height},
    };
    error = artvg_validate_request(vg, surfaces, ARRAY_SIZE(surfaces), ctrl, 0);
    if (error != ARTVG_SUCCESS) {
        return error;
    }

    struct cmd_slot *slot = acquire_slot_for_thread(vg);
    if (!slot) {
        return ARTVG_OUT_OF_RESOURCES;
    }

    if (reserve_command_buffer_space(vg, slot) != ARTVG_SUCCESS) {
        return ARTVG_OUT_OF_RESOURCES;
    }

    uint32_t cmd_count_saved = slot->cmd_count;
    struct mpp_rect dst_rect = {0};
    struct mpp_rect output_rect = {0};

    get_crop_rect(output, &output_rect);
    get_crop_rect(dst, &dst_rect);

    ARTVG_ERR_ROOLBACK(configure_fill_color(slot, gradient), slot, cmd_count_saved);

    uint32_t src_func_sel = COLOR_FILL_EN | FUNC_SELECT(0);
    src_func_sel |= COLOR_FILL_MODE(gradient->precision);
    src_func_sel |= FILL_SPREAD(gradient->spread);

    struct mpp_buf intern_src = {0};
    struct mpp_rect intern_src_rect = {0};
    intern_src.buf_type = MPP_PHY_ADDR;
    intern_src.format = MPP_FMT_ARGB_8888;

    ARTVG_ERR_ROOLBACK(configure_src_surface(vg, slot, &intern_src, NULL, ctrl,
                          src_func_sel, true, &intern_src_rect, output->format), slot, cmd_count_saved);

    ARTVG_ERR_ROOLBACK(configure_dst_surface(vg, slot, dst, ctrl, &dst_rect), slot, cmd_count_saved);

    ARTVG_ERR_ROOLBACK(configure_output(vg, slot, output, ctrl, is_yuv_format(intern_src.format),
                                        &output_rect, 0), slot, cmd_count_saved);

    ARTVG_ERR_ROOLBACK(configure_filter(vg, slot, ctrl, false), slot, cmd_count_saved);

    ARTVG_ERR_ROOLBACK(configure_threshold(vg, slot, ctrl, output->format, false), slot, cmd_count_saved);

    ARTVG_ERR_ROOLBACK(configure_blend_mode_finish(slot, ctrl, vg), slot, cmd_count_saved);

    artvg_log_debug("size %d, stride %d, height %d, format %d, buf_type %d, fd=%d\n",
                    dst->size.width, dst->stride[0], dst->size.height, dst->format, dst->buf_type, dst->fd[0]);

    return ARTVG_SUCCESS;
}

artvg_error_t artvg_get_version(artvg_t *vg, uint32_t *version)
{
    if (!vg || !version)
        return ARTVG_INVALID_PARAM;

    *version = vg->chip_version;

    return ARTVG_SUCCESS;
}

artvg_error_t artvg_show_capabilities(artvg_t *vg)
{
    if (!vg)
        return ARTVG_INVALID_PARAM;

    uint32_t ver = vg->chip_version;
    uint32_t raster_max = ARTVG_IS_VER_101(ver) ? 8192 : 8192;

    printf("=== ArtVG Capabilities ===\n"
           "Chip Version:       v1.%d (0x%03x)\n"
           "Max Resolution:     %ux%u (raster), 2048x2048 (vector)\n",
           ARTVG_IS_VER_101(ver) ? 1 : 0, ver, raster_max, raster_max);

    if (!ARTVG_IS_VER_101(ver)) {
        printf("Unsupported:\n"
               "  %-20s %-22s %s\n"
               "  %-20s %-22s %s\n"
               "  %-20s %-22s %s\n"
               "  %-20s %-22s %s\n"
               "  %-20s %-22s %s\n"
               "  %-20s %-22s %s\n",
               "Capability", "Field/API", "Functions",
               "────────────────────", "──────────────────────", "──────────────────────────",
               "Image Filter", "ctrl->filter", "blit, affine, projective",
               "Threshold", "ctrl->threshold", "all draw ops",
               "Logical Blend", "ctrl->pixel_op", "all draw ops",
               "A4 Format", "MPP_FMT_A4", "all draw ops except clear / fill_gradient");
    }

    printf("==========================\n");

    return ARTVG_SUCCESS;
}


artvg_error_t artvg_dump_cmd(artvg_t *vg)
{
    if (!vg) {
        return ARTVG_INVALID_PARAM;
    }

    /* Dump current thread's slot commands */
    struct cmd_slot *slot = acquire_slot_for_thread(vg);
    if (!slot) {
        artvg_log_err("Failed to acquire slot for dumping\n");
        return ARTVG_OUT_OF_RESOURCES;
    }

    printf("Command slot buffer capacity: %d bytes\n", ARTVG_CMD_SLOT_SIZE);
    printf("Command slot cmd_count: %u\n", slot->cmd_count);

    uint32_t *cmd_data = slot->cmd_buf;
    uint32_t offset = 0;

    while (offset < slot->cmd_count) {
        uint32_t header = cmd_data[offset];
        uint32_t reg_offset = (header >> 16) & 0xFFFF;
        uint32_t reg_count = (header >> 2) & 0x3FFF;
        uint32_t end_flag = header & 0x03;

        (void)reg_offset;
        printf("\n[CMD Header @ 0x%04x] Offset: 0x%04x, RegCount: %u, EndFlag: %u\n",
               (unsigned int)(offset * sizeof(uint32_t)), reg_offset, reg_count, end_flag);

        if (reg_count > 0) {
            printf("  Data:");
            for (uint32_t i = 0; i < reg_count; i++)
            {
                if (i % 4 == 0)
                    printf("\n    ");
                printf("0x%08x ", cmd_data[offset + 1 + i]);
            }
            printf("\n");
        }

        uint32_t cmd_size = reg_count + 1;
        offset += cmd_size;

        if (end_flag == 1)
            offset = ALIGN_2B(offset);
    }
    printf("\n");

    return ARTVG_SUCCESS;
}

artvg_error_t artvg_get_flush_batch(artvg_t *vg, uint32_t *batch_id)
{
    if (!vg)
        return ARTVG_INVALID_PARAM;

    struct cmd_slot *slot = acquire_slot_for_thread(vg);
    if (!slot) {
        return ARTVG_OUT_OF_RESOURCES;
    }

    if (batch_id)
        *batch_id = slot->batch_id;

    return ARTVG_SUCCESS;
}

artvg_error_t artvg_wait_batch_finish(artvg_t *vg, uint32_t batch_id)
{
    artvg_error_t ret = ARTVG_SUCCESS;

    if (!vg)
        return ARTVG_INVALID_PARAM;

    if (batch_id != 0) {
        ret = artvg_drv_command(vg->drv, ARTVG_COMMAND_WAIT_BATCH, &batch_id);
        if (ret != ARTVG_SUCCESS) {
            artvg_log_err("artvg wait batch %u failed\n", batch_id);
            return ARTVG_GENERIC_IO;
        }
        artvg_log_debug("artvg finish batch %d\n", batch_id);
    }

    return ret;
}

artvg_error_t artvg_get_completed_batch(artvg_t *vg, uint32_t *batch_id)
{
    uint32_t completed_batch_id = 0;
    int ret;

    if (!vg)
        return ARTVG_INVALID_PARAM;

    ret = artvg_drv_command(vg->drv, ARTVG_COMMAND_GET_BATCH, &completed_batch_id);
    if (ret != 0) {
        artvg_log_err("artvg get batch %u failed\n", completed_batch_id);
        return ARTVG_GENERIC_IO;
    }

    if (batch_id)
        *batch_id = completed_batch_id;

    return ARTVG_SUCCESS;
}

artvg_error_t artvg_batch_completed(artvg_t *vg, uint32_t flush_batch_id, uint32_t completed_batch_id, bool *completed)
{
    if (!vg)
        return ARTVG_INVALID_PARAM;

    if ((int32_t)(completed_batch_id - flush_batch_id) < 0) {
        if (completed)
            *completed = false;
    } else {
        if (completed)
            *completed = true;
    }

    return ARTVG_SUCCESS;
}

/* ==================== Command queue management ==================== */
artvg_error_t reserve_command_buffer_space(artvg_t *vg, struct cmd_slot *slot)
{
    artvg_error_t ret;

    if (!vg || !slot) {
        return ARTVG_INVALID_PARAM;
    }

    if (slot->cmd_count * sizeof(uint32_t) + VALID_SPACE > ARTVG_CMD_SLOT_SIZE) {
        artvg_log_debug("reserve_command_buffer_space: cmd_count %d, capacity %d, need %d\n",
                        slot->cmd_count, ARTVG_CMD_SLOT_SIZE, VALID_SPACE);
        ret = artvg_flush(vg);
        return ret;
    }
    return ARTVG_SUCCESS;
}

void command_queue_add_command(struct cmd_slot *slot, uint32_t offset, uint32_t reg_count, uint32_t *data, bool end)
{
    uint32_t *cmd_buf = NULL;
    uint32_t cmd_offset = 0;

    if (!slot) {
        artvg_log_err("Failed to acquire slot for command\n");
        return;
    }

    cmd_buf = slot->cmd_buf;
    cmd_offset = slot->cmd_count;

    uint32_t cmd_header = (offset & 0xFFFF) << 16 | (reg_count << 2) | (end ? 0x01 : 0x00);

    memcpy(&cmd_buf[cmd_offset], &cmd_header, sizeof(uint32_t));

    if (reg_count > 0 && data != NULL) {
        memcpy(&cmd_buf[cmd_offset + 1], data, reg_count * sizeof(uint32_t));
    }

    slot->cmd_count += reg_count + 1;

    if (end) {
        slot->cmd_count = ALIGN_2B(slot->cmd_count);
    }
}

/* Transform a 2D point by a given matrix. */
int transform(artvg_point_t *result, float x, float y, artvg_matrix_t *matrix)
{
    float pt_x;
    float pt_y;
    float pt_w;

    pt_x = (x * matrix->m[0][0]) + (y * matrix->m[0][1]) + matrix->m[0][2];
    pt_y = (x * matrix->m[1][0]) + (y * matrix->m[1][1]) + matrix->m[1][2];
    pt_w = (x * matrix->m[2][0]) + (y * matrix->m[2][1]) + matrix->m[2][2];

    if (pt_w <= 0.0f)
        return 0;

    result->x = (int)(pt_x / pt_w);
    result->y = (int)(pt_y / pt_w);

    return 1;
}

artvg_error_t artvg_transform_bounding_box(struct mpp_rect *in_bbx,
                                            artvg_matrix_t *matrix,
                                            struct mpp_rect *clip,
                                            struct mpp_rect *out_bbx)
{
    artvg_point_t temp = {0};

    if(!in_bbx || !matrix || !clip || !out_bbx)
       return ARTVG_INVALID_PARAM;
 
    memset(out_bbx, 0, sizeof(struct mpp_rect));

    if (!transform(&temp, in_bbx->x, in_bbx->y, matrix))
        return ARTVG_INVALID_PARAM;

    out_bbx->x = temp.x;
    out_bbx->y = temp.y;

    /* Transform image point (x, y+height). */
    if (!transform(&temp, in_bbx->x, (in_bbx->y + in_bbx->height), matrix))
        return ARTVG_INVALID_PARAM;
    update_bounding_box(out_bbx, &temp);

    /* Transform image point (x+width, y+height). */
    if (!transform(&temp, (in_bbx->x + in_bbx->width), (in_bbx->y + in_bbx->height),
                   matrix))
        return ARTVG_INVALID_PARAM;
    update_bounding_box(out_bbx, &temp);

    /* Transform image point (x+width, y). */
    if (!transform(&temp, (in_bbx->x + in_bbx->width), in_bbx->y, matrix))
        return ARTVG_INVALID_PARAM;
    update_bounding_box(out_bbx, &temp);

    /* Clip is required */
    if (clip) {
        out_bbx->x = MAX(out_bbx->x, clip->x);
        out_bbx->y = MAX(out_bbx->y, clip->y);
        out_bbx->width = MIN((out_bbx->x + out_bbx->width), (clip->x + clip->width)) - out_bbx->x;
        out_bbx->height = MIN((out_bbx->y + out_bbx->height), (clip->y + clip->height)) - out_bbx->y;
    }

    return ARTVG_SUCCESS;
}


/* ==================== Slot management for multi-threading ==================== */
struct cmd_slot *acquire_slot_for_thread(artvg_t *vg)
{
    uint64_t self = artvg_os_thread_id();
    struct cmd_slot *slot = NULL;

    artvg_os_mutex_lock(vg->os);

    mpp_list_for_each_entry(slot, &vg->used_list, list) {
        if (slot->tid == self) {
            artvg_os_mutex_unlock(vg->os);
            return slot;
        }
    }

    if (!mpp_list_empty(&vg->free_list)) {
        slot = mpp_list_first_entry(&vg->free_list, struct cmd_slot, list);
        mpp_list_del(&slot->list);
        mpp_list_add_tail(&slot->list, &vg->used_list);

        slot->tid = self;
        slot->cmd_count = 0;
        slot->batch_id = 0;

        artvg_os_mutex_unlock(vg->os);
        return slot;
    }

    artvg_os_mutex_unlock(vg->os);

    slot = artvg_os_malloc(sizeof(struct cmd_slot));
    if (!slot) {
        artvg_log_err("Failed to allocate slot\n");
        return NULL;
    }

    memset(slot, 0, sizeof(struct cmd_slot));

    slot->cmd_buf = artvg_os_malloc(ARTVG_CMD_SLOT_SIZE);
    if (!slot->cmd_buf) {
        artvg_log_err("Failed to allocate slot buffer\n");
        artvg_os_free(slot);
        return NULL;
    }

    slot->tid = self;
    slot->cmd_count = 0;

    artvg_os_mutex_lock(vg->os);
    mpp_list_add_tail(&slot->list, &vg->used_list);
    artvg_os_mutex_unlock(vg->os);

    artvg_log_debug("Allocated new slot for thread\n");
    return slot;
}

static void release_slot(artvg_t *vg, struct cmd_slot *slot)
{
    artvg_os_mutex_lock(vg->os);
    if (slot->tid != 0 && slot->cmd_count == 0) {
        mpp_list_del(&slot->list);

        slot->tid = 0;
        slot->cmd_count = 0;
        slot->batch_id = 0;
        slot->flags = 0;
        slot->edge_buffer_size = 0;

        mpp_list_add_tail(&slot->list, &vg->free_list);
    }
    artvg_os_mutex_unlock(vg->os);
}

/* ====================  Buffer utilities ==================== */
void get_crop_rect(const struct mpp_buf *buffer, struct mpp_rect *rect)
{
    if (buffer->crop_en) {
        memcpy(rect, &buffer->crop, sizeof(struct mpp_rect));
    } else {
        rect->x = 0;
        rect->y = 0;
        rect->width = buffer->size.width;
        rect->height = buffer->size.height;
    }
}

/* ====================  Configuration functions ==================== */
artvg_error_t get_crop_phy_addr(struct mpp_buf *buffer, uint32_t addr[], const struct mpp_rect *crop)
{
    int offset = 0;

    if (!buffer || !crop || (addr[0] == 0 && addr[1] == 0 && addr[2] == 0))
        return ARTVG_SUCCESS;

    uint32_t x_offset = crop->x;
    uint32_t y_offset = crop->y;
    const uint32_t *stride = buffer->stride;

    switch (buffer->format) {
    case MPP_FMT_ARGB_8888:
    case MPP_FMT_ABGR_8888:
    case MPP_FMT_RGBA_8888:
    case MPP_FMT_BGRA_8888:
    case MPP_FMT_XRGB_8888:
    case MPP_FMT_XBGR_8888:
    case MPP_FMT_RGBX_8888:
    case MPP_FMT_BGRX_8888:
        addr[0] += x_offset * 4 + y_offset * stride[0];
        break;
    case MPP_FMT_RGB_888:
    case MPP_FMT_BGR_888:
        addr[0] += x_offset * 3 + y_offset * stride[0];
        break;
    case MPP_FMT_ARGB_1555:
    case MPP_FMT_ABGR_1555:
    case MPP_FMT_RGBA_5551:
    case MPP_FMT_BGRA_5551:
    case MPP_FMT_RGB_565:
    case MPP_FMT_BGR_565:
    case MPP_FMT_ARGB_4444:
    case MPP_FMT_ABGR_4444:
    case MPP_FMT_RGBA_4444:
    case MPP_FMT_BGRA_4444:
        addr[0] += x_offset * 2 + y_offset * stride[0];
        break;
    case MPP_FMT_YUV420P:
        addr[0] += x_offset + y_offset * stride[0];
        offset = (x_offset >> 1) + (y_offset >> 1) * stride[1];
        addr[1] += offset;
        addr[2] += offset;
        break;
    case MPP_FMT_NV12:
    case MPP_FMT_NV21:
        addr[0] += x_offset + y_offset * stride[0];
        addr[1] += x_offset + (y_offset >> 1) * stride[1];
        break;
    case MPP_FMT_YUV400:
        addr[0] += x_offset + y_offset * stride[0];
        break;
    case MPP_FMT_YUV422P:
        addr[0] += x_offset + y_offset * stride[0];
        offset = (x_offset >> 1) + y_offset * stride[1];
        addr[1] += offset;
        addr[2] += offset;
        break;
    case MPP_FMT_NV16:
    case MPP_FMT_NV61:
        addr[0] += x_offset + y_offset * stride[0];
        addr[1] += x_offset + y_offset * stride[1];
        break;
    case MPP_FMT_YUYV:
    case MPP_FMT_YVYU:
    case MPP_FMT_UYVY:
    case MPP_FMT_VYUY:
        addr[0] += (x_offset << 1) + y_offset * stride[0];
        break;
    case MPP_FMT_YUV444P:
        addr[0] += x_offset + y_offset * stride[0];
        addr[1] += x_offset + y_offset * stride[1];
        addr[2] += x_offset + y_offset * stride[1];
        break;
    case MPP_FMT_PALETTE8:
    case MPP_FMT_A8:
        addr[0] += x_offset + y_offset * stride[0];
        break;
    case MPP_FMT_A4:
        addr[0] += x_offset / 2 + y_offset * stride[0];
        break;
    default:
        return ARTVG_INVALID_PARAM;
    }

    return ARTVG_SUCCESS;
}

artvg_error_t configure_src_surface(artvg_t *vg, struct cmd_slot *slot,
                                    struct mpp_buf *src, struct mpp_buf *mask,
                                    artvg_ctrl_t *ctrl, uint32_t src_func_select, bool use_csc3,
                                    const struct mpp_rect *rect, enum mpp_pixel_format out_fmt)
{
    uint32_t src_phy_addr[3] = {0};
    uint8_t src_premul_en = 0;
    uint8_t src_is_yuv = false;
    uint8_t output_is_yuv = false;
    artvg_error_t ret = ARTVG_SUCCESS;

    if (!MPP_BUF_PREMULTIPLY_GET(src->flags) && ctrl->alpha_en) {
        src_premul_en = 1;
    }

    if (src->format == MPP_FMT_PALETTE8) {
        ret = configure_palette(vg, slot, src);
        if (ret != ARTVG_SUCCESS) {
            artvg_log_err("configure_src_surface: failed to configure palette, ret=%d\n", ret);
            return ret;
        }
    } else {
        ret = get_phy_addr(vg, src, src_phy_addr);
        if (ret != ARTVG_SUCCESS) {
            artvg_log_err("configure_src_surface: failed to get src physical address, ret=%d\n", ret);
            return ret;
        }
        ret = get_crop_phy_addr(src, src_phy_addr, rect);
        if (ret != ARTVG_SUCCESS) {
            artvg_log_err("configure_src_surface: failed to get crop phy addr, ret=%d\n", ret);
            return ret;
        }
    }

    uint32_t src_color_space = convert_color_space_mode(src->flags);
    uint32_t src_format = map_pixel_format_to_hw(src->format);
    uint32_t src_ctrl = 0;
    src_ctrl |= SRC_INPUT_FORMAT(src_format);
    src_ctrl |= SRC_ALPHA_MODE(ctrl->src_alpha_mode);
    src_ctrl |= SRC_G_ALPHA(ctrl->src_global_alpha);
    src_ctrl |= src_premul_en ? SRC_PRE_MUL_EN : 0;
    src_ctrl |= ctrl->src_premul_mode ? SRC_PRE_MUL_MODE : 0;
    src_ctrl |= ctrl->csc0_pos == ARTVG_CSC0_BEFORE_FILL_COLOR ? 0 : SRC_CSC0_POS;
    src_ctrl |= SRC_CSC0_CSC3_COLOR_SPACE(src_color_space);

    src_is_yuv = is_yuv_format(src->format);
    output_is_yuv = is_yuv_format(out_fmt);
    if ((src_is_yuv && ctrl->alpha_en) ||
        (src_is_yuv && !output_is_yuv)) {
        src_ctrl |= use_csc3 ? SRC_CSC3_EN : SRC_CSC0_EN;
    }

    if (!is_yuv_format(src->format))
        src_ctrl |= SRC_SCAN_ORDER(ctrl->src_scan_order);
    if (src_phy_addr[0] || (src_func_select & FUNC_SELECT(3) || src_func_select & FUNC_SELECT(4))) {
        src_ctrl |= SRC_EN;
    }

    uint32_t src_cmds[] = {
        src_ctrl,                                             // 0x010
        SRC_INPUT_SIZE_SET(rect->width, rect->height),        // 0x014
        SRC_STRIDE_SET(src->stride[0], src->stride[1]),       // 0x018
        src_func_select,                                      // 0x01C
        src_phy_addr[0],                                      // 0x020
        src_phy_addr[1],                                      // 0x024
        src_phy_addr[2],                                      // 0x028
        0,                                                    // 0x02C
    };
    command_queue_add_command(slot, SRC_SURFACE_CTRL, ARRAY_SIZE(src_cmds), src_cmds, false);

    if (ctrl->src_recolor_en)
        command_queue_add_command(slot, SRC_RECOLOR, 1, &ctrl->src_recolor_value, false);

    // configure csc0 coef
    if (is_yuv_format(src->format) && use_csc3 == false) {
        const uint32_t *csc_table_map[] = {
            yuv2rgb_bt601,
            yuv2rgb_bt709,
            yuv2rgb_bt601_full,
            yuv2rgb_bt709_full
        };
        const uint32_t *table = (src_color_space < 4) ? csc_table_map[src_color_space] : yuv2rgb_bt601;

        uint32_t csc_table[CSC_COEFFS_NUM / 2];
        for (int i = 0; i < CSC_COEFFS_NUM; i += 2) {
            csc_table[i / 2] = CSC_COEF_SET_PAIR(table[i], table[i + 1]);
        }

        command_queue_add_command(slot, CSC0_COEF(0), ARRAY_SIZE(csc_table), csc_table, false);
    }

    /* configure mask */
    if (!mask)
        return ARTVG_SUCCESS;

    if (mask->format != MPP_FMT_A8 && mask->format != MPP_FMT_A4) {
        artvg_log_err("mask format is not A8 or A4, mask will not be applied\n");
        return ARTVG_INVALID_PARAM;
    }

    struct mpp_rect mask_rect = {0};
    uint32_t mask_phy_addr[3] = {0};

    get_crop_rect(mask, &mask_rect);

    if (mask->format == MPP_FMT_A4 && (mask_rect.width & 1)) {
        artvg_log_err("mask A4 format requires even width, got %d\n", mask_rect.width);
        return ARTVG_INVALID_PARAM;
    }

    ret = get_phy_addr(vg, mask, mask_phy_addr);
    if (ret != ARTVG_SUCCESS) {
        artvg_log_err("configure_src_surface: failed to get mask physical address, ret=%d\n", ret);
        return ret;
    }
    ret = get_crop_phy_addr(mask, mask_phy_addr, &mask_rect);
    if (ret != ARTVG_SUCCESS) {
        artvg_log_err("configure_src_surface: failed to get mask crop phy addr, ret=%d\n", ret);
        return ret;
    }
    uint32_t mask_cmds[] = {
        MASK_LOW_ADDR_SET(mask_phy_addr[0]), // 0x050
        MASK_STRIDE_SET(mask->stride[0]),    // 0x054
    };

    command_queue_add_command(slot, MASK_LOW_ADDR, ARRAY_SIZE(mask_cmds), mask_cmds, false);
    return ARTVG_SUCCESS;
}

artvg_error_t configure_dst_surface(artvg_t *vg, struct cmd_slot *slot, struct mpp_buf *dst, artvg_ctrl_t *ctrl,
                                    const struct mpp_rect *rect)
{
    uint32_t dst_ctrl = 0;
    uint8_t dst_is_yuv = is_yuv_format(dst->format);

    if (!ctrl || ctrl->alpha_en == false) {
        command_queue_add_command(slot, DST_SURFACE_CTRL, 1, &dst_ctrl, false);
        return ARTVG_SUCCESS;
    }

    uint8_t dst_premul_en = 0;
    if (!MPP_BUF_PREMULTIPLY_GET(dst->flags) && ctrl->alpha_en) {
        dst_premul_en = 1;
    }

    uint32_t dst_phy_addr[3] = {0};
    artvg_error_t ret = get_phy_addr(vg, dst, dst_phy_addr);
    if (ret != ARTVG_SUCCESS) {
        artvg_log_err("configure_dst_surface: failed to get dst physical address, ret=%d\n", ret);
        return ret;
    }

    uint32_t dst_format = map_pixel_format_to_hw(dst->format);
    uint32_t dst_color_space = convert_color_space_mode(dst->flags);

    dst_ctrl |= DST_EN | DST_INPUT_FORMAT(dst_format);
    dst_ctrl |= DST_ALPHA_MODE(ctrl->dst_alpha_mode);
    dst_ctrl |= DST_G_ALPHA(ctrl->dst_global_alpha);
    dst_ctrl |= dst_premul_en ? DST_PRE_MUL_EN : 0;
    dst_ctrl |= ctrl->dst_premul_mode ? DST_PRE_MUL_MODE : 0;
    dst_ctrl |= CSC1_COLOR_SPACE(dst_color_space);

    if (dst_is_yuv && ctrl->alpha_en) {
        dst_ctrl |= DST_CSC1_EN;
    }

    uint32_t dst_cmds[] = {
        dst_ctrl,                                          // 0x0b0
        DST_INPUT_SIZE_SET(rect->width, rect->height),     // 0x0b4
        DST_STRIDE_SET(dst->stride[0], dst->stride[1]),  // 0x0b8
        DST_OFFSET_SET(rect->x, rect->y),                   // 0x0bc
        dst_phy_addr[0],                                   // 0x0c0
        dst_phy_addr[1],                                   // 0x0c4
        dst_phy_addr[2],                                   // 0x0c8
        0,                                                 // 0x0cc
    };
    command_queue_add_command(slot, DST_SURFACE_CTRL, ARRAY_SIZE(dst_cmds), dst_cmds, false);
    return ARTVG_SUCCESS;
}

artvg_error_t configure_output(artvg_t *vg, struct cmd_slot *slot, struct mpp_buf *output, artvg_ctrl_t *ctrl,
                               bool src_is_yuv, const struct mpp_rect *rect,
                               artvg_projective_out_blk_mode_t trans_out_blk_mode)
{
    uint32_t output_phy_addr[3] = {0};
    artvg_error_t ret = get_phy_addr(vg, output, output_phy_addr);
    if (ret != ARTVG_SUCCESS) {
        artvg_log_err("configure_output: failed to get output physical address, ret=%d\n", ret);
        return ret;
    }

    uint32_t output_format = map_pixel_format_to_hw(output->format);
    uint32_t output_color_space = convert_color_space_mode(output->flags);

    uint32_t output_ctrl = 0;
    output_ctrl |= OUTPUT_FORMAT(output_format);
    output_ctrl |= (is_yuv_format(output->format) && (!src_is_yuv || ctrl->alpha_en)) ? OUTPUT_CSC2_EN : 0;
    output_ctrl |= CSC2_COLOR_SPACE(output_color_space);
    output_ctrl |= (trans_out_blk_mode == ARTVG_PROJECTIVE_OUT_BLK_MODE_8X8) ? TRANS_OUT_BLK_MODE : 0;

    /* Dither buffer addr is programmed by kernel in artvg_hw_start;
     * only the enable bit goes into the cmd stream. */
    if (ctrl->output_dither != ARTVG_DITHER_OFF && (output->format >= MPP_FMT_ARGB_1555 && output->format <= MPP_FMT_BGRA_4444)) {
        slot->flags |= ARTVG_REQ_DITHER;
        if (ctrl->output_dither == ARTVG_DITHER_RANDOM) {
            output_ctrl |= RAND_DITHER_EN;
        }
        output_ctrl |= DITHER_EN;
    }

    uint32_t output_cmds[] = {
        output_ctrl,                                             // 0x100
        OUTPUT_SIZE_SET(rect->width, rect->height),             // 0x104
        OUTPUT_STRIDE_SET(output->stride[0], output->stride[1]), // 0x108
        OUTPUT_OFFSET_SET(rect->x, rect->y),                     // 0x10c
        output_phy_addr[0],                                      // 0x110
        output_phy_addr[1],                                      // 0x114
        output_phy_addr[2],                                      // 0x118
        0,                                                       // 0x11c
    };
    command_queue_add_command(slot, OUTPUT_CTRL, ARRAY_SIZE(output_cmds), output_cmds, false);

    return ARTVG_SUCCESS;
}

// ensure the function setting at the end
artvg_error_t configure_blend_mode_finish(struct cmd_slot *slot, artvg_ctrl_t *ctrl, artvg_t *vg)
{
    uint32_t blend_ctrl = 0;

    if (!ctrl || !ctrl->alpha_en) {
        command_queue_add_command(slot, BLENDING_CTRL, 1, &blend_ctrl, true);
        return ARTVG_SUCCESS;
    }

    uint8_t blend_mode = get_blend_mode_value(ctrl->pixel_op);
    uint8_t src_factor_mode = 0;
    uint8_t dst_factor_mode = 0;
    get_blending_factors(ctrl->alpha_rules, &src_factor_mode, &dst_factor_mode);

    blend_ctrl |= ctrl->blend_output_premul ? 0 : RM_PRE_MUL;
    blend_ctrl |= DST_FACTOR_MODE(dst_factor_mode);
    blend_ctrl |= SRC_FACTOR_MODE(src_factor_mode);
    blend_ctrl |= BLEND_MODE(blend_mode);
    blend_ctrl |= ctrl->color_key_en ? CK_EN : 0;
    blend_ctrl |= ctrl->alpha_en ? ALPHA_BLEND_EN : 0;

    uint32_t blend_cmd[] = {
        blend_ctrl,
        ctrl->color_key_value,
    };

    command_queue_add_command(slot, BLENDING_CTRL, ARRAY_SIZE(blend_cmd), blend_cmd, true);

    return ARTVG_SUCCESS;
}

artvg_error_t configure_filter(artvg_t *vg, struct cmd_slot *slot, artvg_ctrl_t *ctrl, bool enable)
{
    uint32_t val = 0;

    if (!enable) {
        command_queue_add_command(slot, IMAGE_FILTER_CTRL, 1, &val, false);
        return ARTVG_SUCCESS;
    }

    artvg_filter_mode_t mode = ctrl->filter.mode;
    slot->flags |= ARTVG_REQ_FILTER;

    uint32_t filter_cmds[3] = {FILTER_EN, 0, 0};   /* CTRL(0x180), COEFF0(0x184), COEFF1(0x188) */
    uint8_t hw_mode;
    uint8_t shift_bit = 0;
    uint8_t abs_enable = 0;
    uint8_t border_type = 0;
    uint32_t reg_count = 1;

    if (mode >= ARTVG_FILTER_MODE_MEAN && mode <= ARTVG_FILTER_MODE_SHARPEN) {
        const filter_template_t *tmpl = &filter_templates[mode - ARTVG_FILTER_MODE_MEAN];
        hw_mode = 3;
        shift_bit = tmpl->shift_bit;
        abs_enable = tmpl->abs_enable;
        reg_count = 3;

        filter_cmds[1] = FILTER_COEFF11(tmpl->coeff[1][1]) |
                         FILTER_COEFF12(tmpl->coeff[1][2]) |
                         FILTER_COEFF20(tmpl->coeff[2][0]) |
                         FILTER_COEFF21(tmpl->coeff[2][1]);
        filter_cmds[2] = FILTER_COEFF00(tmpl->coeff[0][0]) |
                         FILTER_COEFF01(tmpl->coeff[0][1]) |
                         FILTER_COEFF02(tmpl->coeff[0][2]) |
                         FILTER_COEFF10(tmpl->coeff[1][0]);

        filter_cmds[0] |= FILTER_COEFF22(tmpl->coeff[2][2]);
    } else if (mode == ARTVG_FILTER_MODE_CUSTOM) {
        hw_mode = 3;
        shift_bit = ctrl->filter.shift_bit;
        abs_enable = ctrl->filter.abs_enable;
        border_type = ctrl->filter.border_type;
        reg_count = 3;

        filter_cmds[1] = FILTER_COEFF11(ctrl->filter.coeff[1][1]) |
                         FILTER_COEFF12(ctrl->filter.coeff[1][2]) |
                         FILTER_COEFF20(ctrl->filter.coeff[2][0]) |
                         FILTER_COEFF21(ctrl->filter.coeff[2][1]);
        filter_cmds[2] = FILTER_COEFF00(ctrl->filter.coeff[0][0]) |
                         FILTER_COEFF01(ctrl->filter.coeff[0][1]) |
                         FILTER_COEFF02(ctrl->filter.coeff[0][2]) |
                         FILTER_COEFF10(ctrl->filter.coeff[1][0]);

        filter_cmds[0] |= FILTER_COEFF22(ctrl->filter.coeff[2][2]);
    } else {
        hw_mode = mode - ARTVG_FILTER_MODE_MEDIAN;
    }

    filter_cmds[0] |= FILTER_MODE(hw_mode);
    filter_cmds[0] |= FILTER_SHIFT_BIT(shift_bit);
    if (abs_enable)
        filter_cmds[0] |= FILTER_ABS_ENABLE;
    if (border_type)
        filter_cmds[0] |= FILTER_BORDER_TYPE;

    command_queue_add_command(slot, IMAGE_FILTER_CTRL, reg_count, filter_cmds, false);

    return ARTVG_SUCCESS;
}

artvg_error_t configure_threshold(artvg_t *vg, struct cmd_slot *slot, artvg_ctrl_t *ctrl,
                                  enum mpp_pixel_format output_fmt, bool enable)
{
    uint32_t val = 0;

    if (!enable) {
        command_queue_add_command(slot, THRESHOLD_CTRL, 1, &val, false);
        return ARTVG_SUCCESS;
    }

    if (!is_yuv_format(output_fmt)) {
        command_queue_add_command(slot, THRESHOLD_CTRL, 1, &val, false);
        artvg_log_warn("Threshold only applies to YUV format, disable threshold\n");
        return ARTVG_SUCCESS;
    }

    val = THRESHOLD_VALUE(ctrl->threshold.threshold_value) |
          THRESHOLD_MAX_VAL(ctrl->threshold.max_val) |
          (ctrl->threshold.mode ? THRESHOLD_MODE : 0) |
          THRESHOLD_EN;

    command_queue_add_command(slot, THRESHOLD_CTRL, 1, &val, false);
    return ARTVG_SUCCESS;
}

artvg_error_t configure_fill_color(struct cmd_slot *slot, artvg_gradient_t *gradient)
{
    bool is_linear_gradient = gradient->count > 1;
    uint32_t color_lut[256] = {0};
    int32_t need_lut_size = 256;
    void *color_lut_ptr = NULL;
    float x1, y1, x2, y2;
    int32_t offset = 0;
    int32_t h_step = 0;
    int32_t v_step = 0;

    color_lut_ptr = color_lut;

    if (is_linear_gradient) {
        x1 = gradient->start.x;
        y1 = gradient->start.y;
        x2 = gradient->end.x;
        y2 = gradient->end.y;

        if (!gradient->user_color_lut ||
            (gradient->user_color_lut_size != 16 &&
             gradient->user_color_lut_size != 64 &&
             gradient->user_color_lut_size != 256)) {
            if (gradient->user_color_lut) {
                artvg_log_warn("Invalid user_color_lut_size %u, expected 16/64/256. "
                               "Gradient struct may not be initialized. Using internal LUT.\n",
                               gradient->user_color_lut_size);
            }
            switch (gradient->precision) {
            case ARTVG_GRADIENT_PRECISION_16:
                need_lut_size = 16;
                break;
            case ARTVG_GRADIENT_PRECISION_64:
                need_lut_size = 64;
                break;
            case ARTVG_GRADIENT_PRECISION_256:
                need_lut_size = 256;
                break;
            default:
                artvg_log_warn("Unknown gradient precision %d, using default 256\n",
                            gradient->precision);
                need_lut_size = 256;
                break;
            }

            generate_gradient_color_lut(gradient, color_lut_ptr, need_lut_size);
        } else {
            color_lut_ptr = gradient->user_color_lut;
            need_lut_size = gradient->user_color_lut_size;
        }

        calculate_gradient_offset_and_step(x1, y1, x2, y2, &offset, &h_step, &v_step);

        uint32_t grandient_cmds[] = {
            (uint32_t)offset, // 0x034
            (uint32_t)h_step, // 0x038
            (uint32_t)v_step, // 0x03C
        };
        command_queue_add_command(slot, LINEAR_GRAD_OFFSET, ARRAY_SIZE(grandient_cmds), grandient_cmds, false);
        command_queue_add_command(slot, COLOR_LUT(0), need_lut_size, (uint32_t *)color_lut_ptr, false);
    } else {
        uint32_t color = gradient->colors[0];
        command_queue_add_command(slot, SRC_FILL_COLOR, 1, &color, false);
    }

    return ARTVG_SUCCESS;
}

artvg_error_t configure_palette(artvg_t *vg, struct cmd_slot *slot, struct mpp_buf *buf)
{
    void *palette_addr = NULL;
    struct dma_buf_info dma_info = {0};

    if (buf->buf_type == MPP_DMA_BUF_FD) {
        dma_info.fd = buf->fd[0];
        if (artvg_os_dma_buf_map(vg->os, &dma_info, 1024, &palette_addr) != 0) {
            artvg_log_err("configure_palette: map dma buffer failed\n");
            return ARTVG_GENERIC_IO;
        }
        command_queue_add_command(slot, PALETTE_LUT(0), 256, (uint32_t *)palette_addr, false);
        artvg_os_dma_buf_unmap(vg->os, 1024, palette_addr);
    } else if (buf->buf_type == MPP_PHY_ADDR) {
        palette_addr = (void *)(uintptr_t)buf->phy_addr[0];
        command_queue_add_command(slot, PALETTE_LUT(0), 256, (uint32_t *)palette_addr, false);
    }
    return ARTVG_SUCCESS;
}

/* ====================  alloc functions ==================== */
artvg_error_t artvg_alloc_buffer_and_map(artvg_t *vg, uint32_t size, struct dma_buf_info *buf_info, void **addr)
{
    if (vg == NULL || size == 0 || buf_info == NULL || addr == NULL) {
        return ARTVG_INVALID_PARAM;
    }

    size = ALIGN_CACHE_LINE(size);

    if (artvg_os_dma_buf_alloc(vg->os, size, buf_info) != 0) {
        artvg_log_err("alloc dma buffer failed\n");
        return ARTVG_GENERIC_IO;
    }

    if (artvg_os_dma_buf_map(vg->os, buf_info, size, addr) != 0) {
        artvg_log_err("map dma buffer failed\n");
        artvg_os_dma_buf_release(vg->os, buf_info);
        return ARTVG_GENERIC_IO;
    }

    /* Get physical address from OS layer */
    if (artvg_os_dma_buf_get_phy_addr(vg->os, buf_info->fd, &buf_info->phy_addr) != 0) {
        artvg_log_err("get phy addr failed\n");
        artvg_os_dma_buf_unmap(vg->os, size, *addr);
        artvg_os_dma_buf_release(vg->os, buf_info);
        return ARTVG_GENERIC_IO;
    }

    artvg_log_debug("alloc size = %d, buf-info-fd=%d,%x, addr=%p\n", size, buf_info->fd, buf_info->phy_addr, *addr);

    return ARTVG_SUCCESS;
}

artvg_error_t artvg_free_buffer_and_unmap(artvg_t *vg, struct dma_buf_info *buf_info, uint32_t size, void **addr)
{
    if (vg == NULL || buf_info == NULL || addr == NULL) {
        artvg_log_err("free_buffer_and_unmap: invalid parameters\n");
        return ARTVG_INVALID_PARAM;
    }

    if (artvg_os_dma_buf_unmap(vg->os, size, *addr) != 0) {
        artvg_log_err("unmap dma buffer failed\n");
    }

    if (artvg_os_dma_buf_release(vg->os, buf_info) != 0) {
        artvg_log_err("release dma buffer failed\n");
    }

    artvg_log_debug("free size = %d, buf-info-fd=%d,%x, addr=%p\n", size, buf_info->fd, buf_info->phy_addr, *addr);

    *addr = NULL;

    return ARTVG_SUCCESS;
}

artvg_error_t artvg_gradient_fill_color_lut(artvg_gradient_t *gradient, void *color_lut, uint32_t size)
{
    if (!gradient || !color_lut || size == 0)
        return ARTVG_INVALID_PARAM;

    uint32_t need_lut_size = 256;

    switch (gradient->precision) {
      case ARTVG_GRADIENT_PRECISION_NONE:
          artvg_log_err("Cannot fill color LUT when precision is NONE (solid color mode)\n");
          return ARTVG_INVALID_PARAM;
      case ARTVG_GRADIENT_PRECISION_16:
          need_lut_size = 16;
          break;
      case ARTVG_GRADIENT_PRECISION_64:
          need_lut_size = 64;
          break;
      case ARTVG_GRADIENT_PRECISION_256:
          need_lut_size = 256;
          break;
      default:
        artvg_log_warn("Unknown gradient precision %d, using default 256\n",
                              gradient->precision);
        need_lut_size = 256;
        break;
    }

    if (size < need_lut_size) {
        artvg_log_err("filling the color LUT requires a larger buffer, needing %u, actual %u\n", need_lut_size, size);
        return ARTVG_INVALID_PARAM;
    }

    generate_gradient_color_lut(gradient, color_lut, size);
    gradient->user_color_lut = color_lut;
    gradient->user_color_lut_size = size;
    return ARTVG_SUCCESS;
}

static uint8_t map_pixel_format_to_hw(enum mpp_pixel_format format)
{
    // MPP description matches actual hardware description
    return format;
}

static uint8_t convert_color_space_mode(uint8_t flag)
{
    uint8_t value = MPP_BUF_COLOR_SPACE_GET(flag);
    switch (value) {
    case MPP_COLOR_SPACE_BT601:
        return 0x00;
    case MPP_COLOR_SPACE_BT709:
        return 0x01;
    case MPP_COLOR_SPACE_BT601_FULL_RANGE:
        return 0x02;
    case MPP_COLOR_SPACE_BT709_FULL_RANGE:
        return 0x03;
    default:
        artvg_log_warn("Invalid color space flag: %u, using BT601 (0) as default\n", flag);
        return 0;
    }
}

static uint8_t get_blend_mode_value(artvg_pixel_op_t pixel_op)
{
    return (uint8_t)pixel_op;   /* direct BLEND_MODE field encoding */
}

static void get_blending_factors(artvg_alpha_blend_t blend_mode, uint8_t *src_factor_mode, uint8_t *dst_factor_mode)
{
    if (!src_factor_mode || !dst_factor_mode)
        return;

    switch (blend_mode) {
    case ARTVG_BLEND_DEFAULT:
        *src_factor_mode = 2;
        *dst_factor_mode = 3;
        break;
    case ARTVG_BLEND_CLEAR:
        *src_factor_mode = 0;
        *dst_factor_mode = 0;
        break;
    case ARTVG_BLEND_SRC:
        *src_factor_mode = 1;
        *dst_factor_mode = 0;
        break;
    case ARTVG_BLEND_SRC_OVER:
        *src_factor_mode = 1;
        *dst_factor_mode = 3;
        break;
    case ARTVG_BLEND_DST_OVER:
        *src_factor_mode = 5;
        *dst_factor_mode = 1;
        break;
    case ARTVG_BLEND_SRC_IN:
        *src_factor_mode = 4;
        *dst_factor_mode = 0;
        break;
    case ARTVG_BLEND_DST_IN:
        *src_factor_mode = 0;
        *dst_factor_mode = 2;
        break;
    case ARTVG_BLEND_SRC_OUT:
        *src_factor_mode = 5;
        *dst_factor_mode = 0;
        break;
    case ARTVG_BLEND_DST_OUT:
        *src_factor_mode = 0;
        *dst_factor_mode = 3;
        break;
    case ARTVG_BLEND_SRC_ATOP:
        *src_factor_mode = 4;
        *dst_factor_mode = 3;
        break;
    case ARTVG_BLEND_DST_ATOP:
        *src_factor_mode = 5;
        *dst_factor_mode = 2;
        break;
    case ARTVG_BLEND_ADD:
        *src_factor_mode = 1;
        *dst_factor_mode = 1;
        break;
    case ARTVG_BLEND_XOR:
        *src_factor_mode = 5;
        *dst_factor_mode = 3;
        break;
    case ARTVG_BLEND_DST:
        *src_factor_mode = 0;
        *dst_factor_mode = 1;
        break;
    default:
        *src_factor_mode = 2;
        *dst_factor_mode = 3;
        break;
    }
}

/* ====================  Helper functions implementation ==================== */
static void calculate_stride_value(enum mpp_pixel_format fmt, uint32_t input_width, uint32_t stride[])
{
    // Prevent overflow in multiplication (max bytes per pixel is 4)
    if (input_width > (UINT32_MAX / 4)) {
        artvg_log_err("input_width too large: %u\n", input_width);
        stride[0] = stride[1] = stride[2] = 0;
        return;
    }

    switch (fmt) {
    case MPP_FMT_ARGB_8888:
    case MPP_FMT_ABGR_8888:
    case MPP_FMT_RGBA_8888:
    case MPP_FMT_BGRA_8888:
    case MPP_FMT_XRGB_8888:
    case MPP_FMT_XBGR_8888:
    case MPP_FMT_RGBX_8888:
    case MPP_FMT_BGRX_8888:
        stride[0] = ALIGN_8B((input_width * 4));
        stride[1] = 0;
        stride[2] = 0;
        break;
    case MPP_FMT_ARGB_4444:
    case MPP_FMT_ABGR_4444:
    case MPP_FMT_RGBA_4444:
    case MPP_FMT_BGRA_4444:
    case MPP_FMT_RGB_565:
    case MPP_FMT_BGR_565:
    case MPP_FMT_ARGB_1555:
    case MPP_FMT_ABGR_1555:
    case MPP_FMT_RGBA_5551:
    case MPP_FMT_BGRA_5551:
        stride[0] = ALIGN_8B((input_width * 2));
        stride[1] = 0;
        stride[2] = 0;
        break;
    case MPP_FMT_RGB_888:
    case MPP_FMT_BGR_888:
        stride[0] = ALIGN_8B((input_width * 3));
        stride[1] = 0;
        stride[2] = 0;
        break;
    case MPP_FMT_A8:
    case MPP_FMT_PALETTE8:
        stride[0] = ALIGN_8B(input_width);
        stride[1] = 0;
        stride[2] = 0;
        break;
    case MPP_FMT_A4:
        stride[0] = ALIGN_8B((input_width + 1) / 2);
        stride[1] = 0;
        stride[2] = 0;
        break;
    case MPP_FMT_YUV420P:
        stride[0] = ALIGN_8B((input_width));
        stride[1] = ALIGN_8B((input_width / 2));
        stride[2] = ALIGN_8B((input_width / 2));
        break;
    case MPP_FMT_NV21:
    case MPP_FMT_NV12:
        stride[0] = ALIGN_8B((input_width));
        stride[1] = ALIGN_8B((input_width));
        stride[2] = 0;
        break;
    case MPP_FMT_YUV422P:
        stride[0] = ALIGN_8B((input_width));
        stride[1] = ALIGN_8B((input_width / 2));
        stride[2] = ALIGN_8B((input_width / 2));
        break;
    case MPP_FMT_NV16:
    case MPP_FMT_NV61:
        stride[0] = ALIGN_8B((input_width));
        stride[1] = ALIGN_8B((input_width));
        stride[2] = 0;
        break;
    case MPP_FMT_YUYV:
    case MPP_FMT_YVYU:
    case MPP_FMT_UYVY:
    case MPP_FMT_VYUY:
        stride[0] = ALIGN_8B((input_width * 2));
        stride[1] = 0;
        stride[2] = 0;
        break;
    case MPP_FMT_YUV400:
        stride[0] = ALIGN_8B(input_width);
        stride[1] = 0;
        stride[2] = 0;
        break;
    case MPP_FMT_YUV444P:
        stride[0] = ALIGN_8B(input_width);
        stride[1] = ALIGN_8B(input_width);
        stride[2] = ALIGN_8B(input_width);
        break;
    default:
        artvg_log_err("input format error\n");
        break;
    }
}

static void calculate_height_value(enum mpp_pixel_format fmt, uint32_t input_height, uint32_t height[])
{
    if ((fmt >= MPP_FMT_ARGB_8888) && (fmt <= MPP_FMT_BGRA_4444)) {
        height[0] = input_height;
        height[1] = 0;
        height[2] = 0;
        return;
    }

    switch (fmt) {
    case MPP_FMT_A8:
    case MPP_FMT_PALETTE8:
    case MPP_FMT_A4:
        height[0] = ALIGN_2B(input_height);
        height[1] = 0;
        height[2] = 0;
        break;
    case MPP_FMT_YUV420P:
        height[0] = ALIGN_2B(input_height);
        height[1] = ALIGN_2B(input_height / 2);
        height[2] = ALIGN_2B(input_height / 2);
        break;
    case MPP_FMT_NV21:
    case MPP_FMT_NV12:
        height[0] = ALIGN_2B(input_height);
        height[1] = ALIGN_2B(input_height / 2);
        height[2] = 0;
        break;
    case MPP_FMT_YUV422P:
        height[0] = ALIGN_2B(input_height);
        height[1] = ALIGN_2B(input_height);
        height[2] = ALIGN_2B(input_height);
        break;
    case MPP_FMT_NV16:
    case MPP_FMT_NV61:
        height[0] = ALIGN_2B(input_height);
        height[1] = ALIGN_2B(input_height);
        height[2] = 0;
        break;
    case MPP_FMT_YUYV:
    case MPP_FMT_YVYU:
    case MPP_FMT_UYVY:
    case MPP_FMT_VYUY:
        height[0] = ALIGN_2B((input_height));
        height[1] = 0;
        height[2] = 0;
        break;
    case MPP_FMT_YUV400:
        height[0] = ALIGN_2B(input_height);
        height[1] = 0;
        height[2] = 0;
        break;
    case MPP_FMT_YUV444P:
        height[0] = ALIGN_2B(input_height);
        height[1] = ALIGN_2B(input_height);
        height[2] = ALIGN_2B(input_height);
        break;
    default:
        artvg_log_err("input format error\n");
        break;
    }
}

static int get_format_plane_count(enum mpp_pixel_format fmt)
{
    switch (fmt) {
    case MPP_FMT_ARGB_8888:
    case MPP_FMT_ABGR_8888:
    case MPP_FMT_RGBA_8888:
    case MPP_FMT_BGRA_8888:
    case MPP_FMT_XRGB_8888:
    case MPP_FMT_XBGR_8888:
    case MPP_FMT_RGBX_8888:
    case MPP_FMT_BGRX_8888:
    case MPP_FMT_RGB_888:
    case MPP_FMT_BGR_888:
    case MPP_FMT_ARGB_1555:
    case MPP_FMT_ABGR_1555:
    case MPP_FMT_RGBA_5551:
    case MPP_FMT_BGRA_5551:
    case MPP_FMT_RGB_565:
    case MPP_FMT_BGR_565:
    case MPP_FMT_ARGB_4444:
    case MPP_FMT_ABGR_4444:
    case MPP_FMT_RGBA_4444:
    case MPP_FMT_BGRA_4444:
    case MPP_FMT_A8:
    case MPP_FMT_PALETTE8:
    case MPP_FMT_A4:
    case MPP_FMT_YUYV:
    case MPP_FMT_YVYU:
    case MPP_FMT_UYVY:
    case MPP_FMT_VYUY:
    case MPP_FMT_YUV400:
        return 1;
    case MPP_FMT_NV12:
    case MPP_FMT_NV21:
    case MPP_FMT_NV16:
    case MPP_FMT_NV61:
        return 2;
    case MPP_FMT_YUV420P:
    case MPP_FMT_YUV422P:
    case MPP_FMT_YUV444P:
        return 3;
    default:
        return 0;
    }
}

static bool dma_fd_cache_lookup(artvg_t *vg, int fd, uint32_t *phy_addr)
{
    struct dma_fd_entry *entry = NULL;
    bool found = false;

    artvg_os_mutex_lock(vg->os);
    mpp_list_for_each_entry(entry, &vg->fd_map_list, list) {
        if (entry->fd == fd) {
            *phy_addr = entry->phy_addr;
            found = true;
            break;
        }
    }
    artvg_os_mutex_unlock(vg->os);

    return found;
}

static artvg_error_t resolve_dma_fd_phy_addr(artvg_t *vg, int fd, uint32_t *phy_addr)
{
    uint32_t direct_phy_addr = 0;
    int ret;

    if (fd <= 0) {
        artvg_log_err("get_phy_addr: invalid fd %d\n", fd);
        return ARTVG_INVALID_PARAM;
    }

    ret = artvg_os_dma_buf_get_phy_addr(vg->os, fd, &direct_phy_addr);
    if (ret == 0) {
        *phy_addr = direct_phy_addr;
        return ARTVG_SUCCESS;
    }

    if (ret == -EBADF || ret == -ENOTTY || ret == -EINVAL) {
        artvg_log_err("get_phy_addr: fd %d is not a valid dma-buf (%d)\n", fd, ret);
        return ARTVG_INVALID_PARAM;
    }

    if (dma_fd_cache_lookup(vg, fd, phy_addr))
        return ARTVG_SUCCESS;

    /* Direct query only covers exporters implementing get_phy_addr
     * (CMA/MPP heap and DRM prime). */
    if (ret == -EFAULT) {
        artvg_log_err("get_phy_addr: fd %d is not a CMA/MPP heap or its exporter has no get_phy_addr; "
                      "cannot get physical address directly, call artvg_add_dma_buf()\n", fd);
        return ARTVG_NOT_SUPPORTED;
    }

    artvg_log_err("get_phy_addr: direct query failed for fd %d (%d)\n", fd, ret);
    return ARTVG_GENERIC_IO;
}

static artvg_error_t validate_dma_buf_geometry(artvg_t *vg, const struct mpp_buf *buf,
                                               int planes)
{
    uint32_t height[3] = {0};
    uint32_t size;

    if (buf->size.height <= 0)
        return ARTVG_INVALID_PARAM;

    calculate_height_value(buf->format, buf->size.height, height);

    for (int i = 0; i < planes; i++) {
        uint64_t need = (uint64_t)buf->stride[i] * height[i];

        if (artvg_os_dma_buf_get_size(vg->os, buf->fd[i], &size) == 0 &&
            need > size) {
            artvg_log_err("dma buf: plane %d needs %llu bytes, dmabuf size is %u\n",
                          i, (unsigned long long)need, size);
            return ARTVG_INVALID_PARAM;
        }
    }

    return ARTVG_SUCCESS;
}

static artvg_error_t get_phy_addr(artvg_t *vg, struct mpp_buf *buffer, uint32_t phy_addr[])
{
    int plane_count;

    if (!vg || !buffer || !phy_addr) {
        return ARTVG_INVALID_PARAM;
    }

    if (buffer->buf_type == MPP_DMA_BUF_FD) {
        plane_count = get_format_plane_count(buffer->format);
        if (plane_count <= 0) {
            artvg_log_err("get_phy_addr: unsupported format %d\n", buffer->format);
            return ARTVG_INVALID_PARAM;
        }

        if (validate_dma_buf_geometry(vg, buffer, plane_count) != ARTVG_SUCCESS)
            return ARTVG_INVALID_PARAM;

        for (int i = 0; i < plane_count; i++) {
            artvg_error_t ret = resolve_dma_fd_phy_addr(vg, buffer->fd[i], &phy_addr[i]);
            if (ret != ARTVG_SUCCESS)
                return ret;
        }

        return ARTVG_SUCCESS;
    } else if (buffer->buf_type == MPP_PHY_ADDR) {
        phy_addr[0] = buffer->phy_addr[0];
        phy_addr[1] = buffer->phy_addr[1];
        phy_addr[2] = buffer->phy_addr[2];
        return ARTVG_SUCCESS;
    }

    return ARTVG_INVALID_PARAM;
}

static void dma_fd_cache_remove_locked(artvg_t *vg, int fd)
{
    struct dma_fd_entry *entry = NULL;
    struct dma_fd_entry *node = NULL;

    mpp_list_for_each_entry_safe(entry, node, &vg->fd_map_list, list) {
        if (entry->fd == fd) {
            mpp_list_del(&entry->list);
            artvg_os_free(entry);
        }
    }
}

static artvg_error_t dma_fd_cache_add_locked(artvg_t *vg, int fd, uint32_t phy_addr)
{
    struct dma_fd_entry *entry = artvg_os_malloc(sizeof(*entry));

    if (!entry)
        return ARTVG_OUT_OF_MEMORY;

    entry->fd = fd;
    entry->phy_addr = phy_addr;

    dma_fd_cache_remove_locked(vg, fd);
    mpp_list_add_tail(&entry->list, &vg->fd_map_list);
    return ARTVG_SUCCESS;
}

static artvg_error_t map_buf_error(int ret)
{
    if (ret == -EBADF || ret == -EINVAL)
        return ARTVG_INVALID_PARAM;
    if (ret == -EOPNOTSUPP)
        return ARTVG_NOT_SUPPORTED;
    return ARTVG_GENERIC_IO;
}

static artvg_error_t remove_dma_buf_locked(artvg_t *vg, struct mpp_buf *buf)
{
    int planes;
    int ret;

    if (!vg || !buf || buf->buf_type != MPP_DMA_BUF_FD)
        return ARTVG_INVALID_PARAM;

    planes = get_format_plane_count(buf->format);
    if (planes <= 0)
        return ARTVG_INVALID_PARAM;

    ret = artvg_drv_command(vg->drv, ARTVG_COMMAND_UNMAP_BUF, buf);
    if (ret < 0) {
        artvg_log_err("artvg_remove_dma_buf: unmap failed (%d)\n", ret);
        return ARTVG_GENERIC_IO;
    }

    for (int i = 0; i < planes; i++) {
        if (buf->fd[i] > 0)
            dma_fd_cache_remove_locked(vg, buf->fd[i]);
    }

    return ARTVG_SUCCESS;
}

static artvg_error_t add_dma_buf_locked(artvg_t *vg, struct mpp_buf *buf)
{
    int planes;
    int valid = 0;
    int ret;

    if (!vg || !buf || buf->buf_type != MPP_DMA_BUF_FD)
        return ARTVG_INVALID_PARAM;

    planes = get_format_plane_count(buf->format);
    if (planes <= 0)
        return ARTVG_INVALID_PARAM;

    for (int i = 0; i < planes; i++) {
        if (buf->fd[i] > 0)
            valid++;
    }
    if (valid == 0)
        return ARTVG_INVALID_PARAM;

    ret = artvg_drv_command(vg->drv, ARTVG_COMMAND_MAP_BUF, buf);
    if (ret < 0) {
        artvg_log_err("artvg_add_dma_buf: map failed (%d)\n", ret);
        return map_buf_error(ret);
    }

    for (int i = 0; i < planes; i++) {
        if (buf->fd[i] <= 0)
            continue;
        ret = dma_fd_cache_add_locked(vg, buf->fd[i], buf->phy_addr[i]);
        if (ret != ARTVG_SUCCESS) {
            while (i-- > 0) {
                if (buf->fd[i] > 0)
                    dma_fd_cache_remove_locked(vg, buf->fd[i]);
            }
            /* MAP may return an existing mapping, do not unmap it here. */
            return ret;
        }
    }

    return ARTVG_SUCCESS;
}

artvg_error_t artvg_add_dma_buf(artvg_t *vg, struct mpp_buf *buf)
{
    artvg_error_t ret;

    if (!vg)
        return ARTVG_INVALID_PARAM;

    artvg_os_mutex_lock(vg->os);
    ret = add_dma_buf_locked(vg, buf);
    artvg_os_mutex_unlock(vg->os);
    return ret;
}

artvg_error_t artvg_remove_dma_buf(artvg_t *vg, struct mpp_buf *buf)
{
    artvg_error_t ret;

    if (!vg)
        return ARTVG_INVALID_PARAM;

    artvg_os_mutex_lock(vg->os);
    ret = remove_dma_buf_locked(vg, buf);
    artvg_os_mutex_unlock(vg->os);
    return ret;
}

static void clean_up_fd_map_list(artvg_t *vg)
{
    struct dma_fd_entry *entry = NULL;
    struct dma_fd_entry *node = NULL;

    if (!vg) {
        return;
    }

    /* Driver close releases any kernel mappings left on this client. */
    artvg_os_mutex_lock(vg->os);
    mpp_list_for_each_entry_safe(entry, node, &vg->fd_map_list, list) {
        mpp_list_del(&entry->list);
        artvg_os_free(entry);
    }
    artvg_os_mutex_unlock(vg->os);
}

static void update_bounding_box(struct mpp_rect *box, artvg_point_t *point)
{
    // Expand bounding box to include the new point
    int32_t right = box->x + box->width;
    int32_t bottom = box->y + box->height;

    if (point->x < box->x) {
        box->width += (box->x - point->x);
        box->x = point->x;
    }
    if (point->y < box->y) {
        box->height += (box->y - point->y);
        box->y = point->y;
    }
    if (point->x > right) {
        box->width = point->x - box->x;
    }
    if (point->y > bottom) {
        box->height = point->y - box->y;
    }
}

artvg_error_t artvg_validate_dither_scan_order(artvg_ctrl_t *ctrl)
{
    if (!ctrl)
        return ARTVG_INVALID_PARAM;

    if (ctrl->output_dither != ARTVG_DITHER_OFF && ctrl->src_scan_order != ARTVG_SCAN_TB_LR) {
        artvg_log_err("dither mode %d not supported when src_scan_order is not ARTVG_SCAN_TB_LR\n",
                      ctrl->output_dither);
        return ARTVG_NOT_SUPPORTED;
    }
    return ARTVG_SUCCESS;
}

static int calculate_gradient_offset_and_step(float x1, float y1, float x2, float y2,
                                        int32_t *offset, int32_t *h_step, int32_t *v_step)
{
    float dx = x2 - x1;
    float dy = y2 - y1;
    float len = dx * dx + dy * dy;
    float offset_val;

    if (len < 1e-12) {
        dx = 1.0f;
        dy = 0.0f;
        len = 1.0f;
        artvg_log_warn("Gradient line is too small, using a default gradient line.\n");
    }

    dx = dx / len;
    dy = dy / len;
    offset_val = -dx * x1 - dy * y1;
    *offset = (int)(offset_val * 65536);
    *h_step = (int)(dx * 65536);
    *v_step = (int)(dy * 65536);
    return 0;
}

static void generate_gradient_color_lut(artvg_gradient_t *grad, uint32_t *lut, uint32_t lut_size)
{
    if (grad->count < 2) {
        artvg_log_err("error stop number:%u", grad->count);
        return;
    }

    int scaled_stops[VLC_MAX_GRADIENT_STOPS];
    for (uint32_t i = 0; i < grad->count; i++) {
        scaled_stops[i] = (grad->stops[i] * (lut_size - 1) + 127) / 255;
    }

    int start_idx = scaled_stops[0];
    for (int i = 0; i < start_idx; i++) lut[i] = grad->colors[0];

    for (uint32_t seg = 0; seg < grad->count - 1; seg++) {
        int seg_start = scaled_stops[seg];
        int seg_end   = scaled_stops[seg + 1];
        if (seg_start >= seg_end) continue;

        uint32_t color1 = grad->colors[seg];
        uint32_t color2 = grad->colors[seg + 1];
        uint8_t a1 = (color1 >> 24) & 0xFF, r1 = (color1 >> 16) & 0xFF, g1 = (color1 >> 8) & 0xFF, b1 = color1 & 0xFF;
        uint8_t a2 = (color2 >> 24) & 0xFF, r2 = (color2 >> 16) & 0xFF, g2 = (color2 >> 8) & 0xFF, b2 = color2 & 0xFF;

        int step = seg_end - seg_start;
        for (int idx = seg_start; idx < seg_end; idx++) {
            int ratio_num = idx - seg_start;
            uint8_t a = (uint8_t)((a1 * (step - ratio_num) + a2 * ratio_num + step / 2) / step);
            uint8_t r = (uint8_t)((r1 * (step - ratio_num) + r2 * ratio_num + step / 2) / step);
            uint8_t g = (uint8_t)((g1 * (step - ratio_num) + g2 * ratio_num + step / 2) / step);
            uint8_t b = (uint8_t)((b1 * (step - ratio_num) + b2 * ratio_num + step / 2) / step);
            lut[idx] = (a << 24) | (r << 16) | (g << 8) | b;
        }
    }

    int end_idx = scaled_stops[grad->count - 1];
    for (int i = end_idx; i < lut_size; i++)
        lut[i] = grad->colors[grad->count - 1];
}
