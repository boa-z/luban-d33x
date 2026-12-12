// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 * Authors:  Zixuan Zhou <zixuan.zhou@artinchip.com>
 */

#include "panel_dsi.h"

int mipi_dsi_generic_send(struct aic_panel *panel, const u8 *data, size_t size)
{
	u8 type;

	switch (size) {
	case 0:
		type = MIPI_DSI_GENERIC_SHORT_WRITE_0_PARAM;
		break;

	case 1:
		type = MIPI_DSI_GENERIC_SHORT_WRITE_1_PARAM;
		break;

	case 2:
		type = MIPI_DSI_GENERIC_SHORT_WRITE_2_PARAM;
		break;

	default:
		type = MIPI_DSI_GENERIC_LONG_WRITE;
		break;
	}

	return panel->callbacks.di_send_cmd((u32)type, data, size);
}

int mipi_dsi_dcs_send(struct aic_panel *panel, const u8 *data, size_t size)
{
	u8 type;

	switch (size) {
	case 0:
		return -EINVAL;

	case 1:
		type = MIPI_DSI_DCS_SHORT_WRITE;
		break;

	case 2:
		type = MIPI_DSI_DCS_SHORT_WRITE_PARAM;
		break;

	default:
		type = MIPI_DSI_DCS_LONG_WRITE;
		break;
	}

	return panel->callbacks.di_send_cmd((u32)type, data, size);
}

int panel_dsi_dcs_set_display_on(struct aic_panel *panel)
{
	static const u8 data[] = { MIPI_DCS_SET_DISPLAY_ON };

	return mipi_dsi_dcs_send(panel, data, ARRAY_SIZE(data));
}

int panel_dsi_dcs_set_display_off(struct aic_panel *panel)
{
	static const u8 data[] = { MIPI_DCS_SET_DISPLAY_OFF };

	return mipi_dsi_dcs_send(panel, data, ARRAY_SIZE(data));
}

int panel_dsi_dcs_exit_sleep_mode(struct aic_panel *panel)
{
	static const u8 data[] = { MIPI_DCS_EXIT_SLEEP_MODE };

	return mipi_dsi_dcs_send(panel, data, ARRAY_SIZE(data));
}

int panel_dsi_dcs_enter_sleep_mode(struct aic_panel *panel)
{
	static const u8 data[] = { MIPI_DCS_ENTER_SLEEP_MODE };

	return mipi_dsi_dcs_send(panel, data, ARRAY_SIZE(data));
}

void panel_dsi_send_prepare(struct aic_panel *panel)
{
	if (panel && panel->callbacks.di_set_videomode)
		panel->callbacks.di_set_videomode(panel->vm, false);
}

void panel_dsi_setup_realmode(struct aic_panel *panel)
{
	if (panel && panel->callbacks.di_set_videomode)
		panel->callbacks.di_set_videomode(panel->vm, true);
}
