// SPDX-License-Identifier: GPL-2.0-only
/*
 * The CDI (Command Data Interface) LP command decoding of ArtInChip DSI Rx
 * controller driver.
 *
 * Copyright (C) 2020-2025 ArtInChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#include <linux/kernel.h>

#include "aic_dsi_rx.h"

/*
 * CDI-specific debug switch, kept private to this file: LP command decode logs
 * are orthogonal to the video/buffer path gated by debug in
 * aic_dsi_rx_buf.c, so they get their own knob (sysfs: .../parameters/cdi_debug)
 * instead of borrowing another bit from the module-wide debug mask.
 */
static u32 cdi_debug;
module_param(cdi_debug, uint, 0644);
MODULE_PARM_DESC(cdi_debug, "Enable CDI LP command decode logs (nonzero = on)");

#define DSI_CDI_INFO(fmt, args...) \
	do { \
		if (cdi_debug) \
			pr_info(fmt, ##args); \
	} while (0)

/*
 * CDI (Command Data Interface) LP-RX command decoding.
 *
 * This controller sits on the peripheral (display) side of the DSI link, so
 * the LP-RX FIFO carries Processor-to-Peripheral transactions. A packet is
 * read from DSI_CDI_LPRX_DATA one word at a time: the first word is the header
 * (struct aic_dsi_cdi_rx_head), any following words are payload bytes in LSB
 * order. The Data Type (DT) values and the DCS command codes below are the
 * standard MIPI definitions from <video/mipi_display.h>.
 *
 * Short packets pack their two data bytes into the header WORD_CNT field
 * (DATA0 = low byte, DATA1 = high byte); long packets use WORD_CNT as the
 * payload length in bytes and stream the payload after the header.
 */
#define DSI_CDI_RX_MAX_PLD	64	/* payload bytes kept for logging */
#define DSI_CDI_RX_DRAIN_MAX	1024	/* safety cap (words) when draining FIFO */

struct aic_dsi_cdi_dt {
	u8		dt;
	bool		is_long;	/* long packet: payload follows header */
	bool		is_dcs;		/* DATA0 / payload[0] is a DCS command */
	const char	*name;
};

/* Processor-to-Peripheral transaction types this peripheral may receive. */
static const struct aic_dsi_cdi_dt g_dsi_cdi_rx_dt[] = {
	{ MIPI_DSI_DCS_SHORT_WRITE, false, true, "DCS Short Write (no param)" },
	{ MIPI_DSI_DCS_SHORT_WRITE_PARAM, false, true, "DCS Short Write (1 param)" },
	{ MIPI_DSI_DCS_LONG_WRITE, true, true, "DCS Long Write" },
	{ MIPI_DSI_DCS_READ, false, true, "DCS Read Request" },
	{ MIPI_DSI_GENERIC_SHORT_WRITE_0_PARAM, false, false, "Generic Short Write (0 param)" },
	{ MIPI_DSI_GENERIC_SHORT_WRITE_1_PARAM, false, false, "Generic Short Write (1 param)" },
	{ MIPI_DSI_GENERIC_SHORT_WRITE_2_PARAM, false, false, "Generic Short Write (2 param)" },
	{ MIPI_DSI_GENERIC_LONG_WRITE, true, false, "Generic Long Write" },
	{ MIPI_DSI_GENERIC_READ_REQUEST_0_PARAM, false, false, "Generic Read Request (0 param)" },
	{ MIPI_DSI_GENERIC_READ_REQUEST_1_PARAM, false, false, "Generic Read Request (1 param)" },
	{ MIPI_DSI_GENERIC_READ_REQUEST_2_PARAM, false, false, "Generic Read Request (2 param)" },
	{ MIPI_DSI_SET_MAXIMUM_RETURN_PACKET_SIZE, false, false, "Set Max Return Packet Size" },
	{ MIPI_DSI_COLOR_MODE_OFF, false, false, "Color Mode Off" },
	{ MIPI_DSI_COLOR_MODE_ON, false, false, "Color Mode On" },
	{ MIPI_DSI_SHUTDOWN_PERIPHERAL, false, false, "Shutdown Peripheral" },
	{ MIPI_DSI_TURN_ON_PERIPHERAL, false, false, "Turn On Peripheral" },
	{ MIPI_DSI_NULL_PACKET, true, false, "Null Packet" },
	{ MIPI_DSI_BLANKING_PACKET, true, false, "Blanking Packet" },
	{ MIPI_DSI_END_OF_TRANSMISSION, false, false, "End of Transmission (EoTp)" },
};

/* Common standard MIPI DCS commands (see <video/mipi_display.h>). */
struct aic_dsi_cdi_dcs {
	u8		cmd;
	const char	*name;
};

static const struct aic_dsi_cdi_dcs g_dsi_cdi_dcs[] = {
	{ MIPI_DCS_NOP, "NOP" },
	{ MIPI_DCS_SOFT_RESET, "SOFT_RESET" },
	{ MIPI_DCS_GET_DISPLAY_ID, "GET_DISPLAY_ID" },
	{ MIPI_DCS_GET_RED_CHANNEL, "GET_RED_CHANNEL" },
	{ MIPI_DCS_GET_GREEN_CHANNEL, "GET_GREEN_CHANNEL" },
	{ MIPI_DCS_GET_BLUE_CHANNEL, "GET_BLUE_CHANNEL" },
	{ MIPI_DCS_GET_DISPLAY_STATUS, "GET_DISPLAY_STATUS" },
	{ MIPI_DCS_GET_POWER_MODE, "GET_POWER_MODE" },
	{ MIPI_DCS_GET_ADDRESS_MODE, "GET_ADDRESS_MODE" },
	{ MIPI_DCS_GET_PIXEL_FORMAT, "GET_PIXEL_FORMAT" },
	{ MIPI_DCS_GET_DISPLAY_MODE, "GET_DISPLAY_MODE" },
	{ MIPI_DCS_GET_SIGNAL_MODE, "GET_SIGNAL_MODE" },
	{ MIPI_DCS_GET_DIAGNOSTIC_RESULT, "GET_DIAGNOSTIC_RESULT" },
	{ MIPI_DCS_ENTER_SLEEP_MODE, "ENTER_SLEEP_MODE" },
	{ MIPI_DCS_EXIT_SLEEP_MODE, "EXIT_SLEEP_MODE" },
	{ MIPI_DCS_ENTER_PARTIAL_MODE, "ENTER_PARTIAL_MODE" },
	{ MIPI_DCS_ENTER_NORMAL_MODE, "ENTER_NORMAL_MODE" },
	{ MIPI_DCS_EXIT_INVERT_MODE, "EXIT_INVERT_MODE" },
	{ MIPI_DCS_ENTER_INVERT_MODE, "ENTER_INVERT_MODE" },
	{ MIPI_DCS_SET_GAMMA_CURVE, "SET_GAMMA_CURVE" },
	{ MIPI_DCS_SET_DISPLAY_OFF, "SET_DISPLAY_OFF" },
	{ MIPI_DCS_SET_DISPLAY_ON, "SET_DISPLAY_ON" },
	{ MIPI_DCS_SET_COLUMN_ADDRESS, "SET_COLUMN_ADDRESS" },
	{ MIPI_DCS_SET_PAGE_ADDRESS, "SET_PAGE_ADDRESS" },
	{ MIPI_DCS_WRITE_MEMORY_START, "WRITE_MEMORY_START" },
	{ MIPI_DCS_WRITE_LUT, "WRITE_LUT" },
	{ MIPI_DCS_READ_MEMORY_START, "READ_MEMORY_START" },
	{ MIPI_DCS_SET_PARTIAL_ROWS, "SET_PARTIAL_ROWS" },
	{ MIPI_DCS_SET_PARTIAL_COLUMNS, "SET_PARTIAL_COLUMNS" },
	{ MIPI_DCS_SET_SCROLL_AREA, "SET_SCROLL_AREA" },
	{ MIPI_DCS_SET_TEAR_OFF, "SET_TEAR_OFF" },
	{ MIPI_DCS_SET_TEAR_ON, "SET_TEAR_ON" },
	{ MIPI_DCS_SET_ADDRESS_MODE, "SET_ADDRESS_MODE" },
	{ MIPI_DCS_SET_SCROLL_START, "SET_SCROLL_START" },
	{ MIPI_DCS_EXIT_IDLE_MODE, "EXIT_IDLE_MODE" },
	{ MIPI_DCS_ENTER_IDLE_MODE, "ENTER_IDLE_MODE" },
	{ MIPI_DCS_SET_PIXEL_FORMAT, "SET_PIXEL_FORMAT" },
	{ MIPI_DCS_WRITE_MEMORY_CONTINUE, "WRITE_MEMORY_CONTINUE" },
	{ MIPI_DCS_READ_MEMORY_CONTINUE, "READ_MEMORY_CONTINUE" },
	{ MIPI_DCS_SET_TEAR_SCANLINE, "SET_TEAR_SCANLINE" },
	{ MIPI_DCS_GET_SCANLINE, "GET_SCANLINE" },
	{ MIPI_DCS_SET_DISPLAY_BRIGHTNESS, "SET_DISPLAY_BRIGHTNESS" },
	{ MIPI_DCS_GET_DISPLAY_BRIGHTNESS, "GET_DISPLAY_BRIGHTNESS" },
	{ MIPI_DCS_WRITE_CONTROL_DISPLAY, "WRITE_CONTROL_DISPLAY" },
	{ MIPI_DCS_GET_CONTROL_DISPLAY, "GET_CONTROL_DISPLAY" },
	{ MIPI_DCS_WRITE_POWER_SAVE, "WRITE_POWER_SAVE" },
	{ MIPI_DCS_GET_POWER_SAVE, "GET_POWER_SAVE" },
	{ MIPI_DCS_SET_CABC_MIN_BRIGHTNESS, "SET_CABC_MIN_BRIGHTNESS" },
	{ MIPI_DCS_GET_CABC_MIN_BRIGHTNESS, "GET_CABC_MIN_BRIGHTNESS" },
	{ MIPI_DCS_READ_DDB_START, "READ_DDB_START" },
	{ MIPI_DCS_READ_DDB_CONTINUE, "READ_DDB_CONTINUE" },
};

static const struct aic_dsi_cdi_dt *aic_dsi_cdi_dt_lookup(u32 dt)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(g_dsi_cdi_rx_dt); i++)
		if (g_dsi_cdi_rx_dt[i].dt == dt)
			return &g_dsi_cdi_rx_dt[i];

	return NULL;
}

static const char *aic_dsi_cdi_dcs_name(u32 cmd)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(g_dsi_cdi_dcs); i++)
		if (g_dsi_cdi_dcs[i].cmd == cmd)
			return g_dsi_cdi_dcs[i].name;

	return "UNKNOWN";
}

/*
 * Drain the payload words of a long packet from the LP-RX FIFO. The caller has
 * already popped the header word. Only the first DSI_CDI_RX_MAX_PLD bytes are
 * retained for logging, but the whole packet is drained (capped to keep the
 * ISR bounded) so the next packet's header stays word-aligned in the FIFO.
 * Returns the number of payload bytes stored in @pld.
 */
static u32 aic_dsi_cdi_read_payload(struct aic_dsi *dsi, u32 wc, u8 *pld)
{
	u32 words = DIV_ROUND_UP(wc, 4);
	u32 keep = min_t(u32, wc, DSI_CDI_RX_MAX_PLD);
	u32 i, n = 0, w;

	for (i = 0; i < words && i < DSI_CDI_RX_DRAIN_MAX; i++) {
		w = aic_dsi_cdi_rx_data(dsi);
		if (n >= keep)
			continue;
		pld[n++] = w & 0xff;
		if (n < keep)
			pld[n++] = (w >> 8) & 0xff;
		if (n < keep)
			pld[n++] = (w >> 16) & 0xff;
		if (n < keep)
			pld[n++] = (w >> 24) & 0xff;
	}

	if (words > DSI_CDI_RX_DRAIN_MAX)
		DSI_CDI_INFO("[DSI Rx] CDI: %u B payload exceeds drain cap, truncated\n", wc);

	return n;
}

/*
 * Decode one LP-RX packet from DSI_CDI_LPRX_DATA. Called from the ISR when
 * LPRX_PACKET_VALID fires (see aic_dsi_check_cdi_irq() in aic_dsi_rx_buf.c).
 * Consumes the header word plus, for long packets, the following payload
 * words, so the FIFO is left ready for the next packet.
 */
int aic_dsi_handle_cdi(struct aic_dsi *dsi)
{
	u32 rx_data = aic_dsi_cdi_rx_data(dsi);
	struct aic_dsi_cdi_rx_head *head = (struct aic_dsi_cdi_rx_head *)&rx_data;
	const struct aic_dsi_cdi_dt *type;
	u32 vc = head->vc, dt = head->data_type, wc = head->cnt;
	u8 pld[DSI_CDI_RX_MAX_PLD];
	u32 data0, data1, n = 0;

	type = aic_dsi_cdi_dt_lookup(dt);
	if (!type) {
		DSI_CDI_INFO("[DSI Rx] CDI Rx: VC%u reserved DT 0x%02x, word/data 0x%04x\n",
			     vc, dt, wc);
		return 0;
	}

	if (type->is_long) {
		/* WORD_CNT is the payload length in bytes; payload follows. */
		n = aic_dsi_cdi_read_payload(dsi, wc, pld);
		DSI_CDI_INFO("[DSI Rx] CDI Rx: VC%u %s (DT 0x%02x), %u byte payload\n",
			     vc, type->name, dt, wc);
		if (type->is_dcs && n >= 1)
			DSI_CDI_INFO("  DCS cmd 0x%02x (%s), %u param byte(s)\n",
				     pld[0], aic_dsi_cdi_dcs_name(pld[0]), n - 1);
		if (n)
			DSI_CDI_INFO("  payload[%u]: %*ph\n",
				     n, (int)min_t(u32, n, 16U), pld);
	} else {
		/* Short packet: WORD_CNT packs DATA0 (low) / DATA1 (high). */
		data0 = wc & 0xff;
		data1 = (wc >> 8) & 0xff;
		DSI_CDI_INFO("[DSI Rx] CDI Rx: VC%u %s (DT 0x%02x), DATA0 0x%02x DATA1 0x%02x\n",
			     vc, type->name, dt, data0, data1);
		if (type->is_dcs)
			DSI_CDI_INFO("  DCS cmd 0x%02x (%s), param 0x%02x\n",
				     data0, aic_dsi_cdi_dcs_name(data0), data1);
	}

	return 0;
}
