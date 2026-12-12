// SPDX-License-Identifier: GPL-2.0-only
/*
 * I2C driver of ArtInChip SoC
 *
 * Copyright (C) 2020-2026 ArtInChip Technology Co., Ltd.
 * Authors:  dwj <weijie.ding@artinchip.com>
 */

#include <linux/delay.h>
#include <linux/err.h>
#include <linux/errno.h>
#include <linux/export.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/pm_runtime.h>
#include <linux/reset.h>
#include <linux/device.h>

#include "i2c-artinchip.h"

static void i2c_config_fifo_master(struct aic_i2c_dev *i2c_dev)
{
	/* Configure Tx/Rx FIFO threshold levels */
	i2c_writel(i2c_dev, I2C_TXFIFO_THRESHOLD, I2C_TX_TL);
	i2c_writel(i2c_dev, I2C_RXFIFO_THRESHOLD, I2C_RX_TL);
}

static int i2c_set_timmings_master(struct aic_i2c_dev *i2c_dev)
{
	const char *mode_str;
	u32 ic_clk;
	int ret;

	if (!i2c_dev->scl_hcnt || !i2c_dev->scl_lcnt) {
		ic_clk = clk_get_rate(i2c_dev->clk);
		if (!ic_clk) {
			dev_err(i2c_dev->dev, "get i2c clock rate failed\n");
			return -EINVAL;
		}

		ret = i2c_scl_cnt(ic_clk, i2c_dev->target_rate,
					&i2c_dev->scl_hcnt, &i2c_dev->scl_lcnt);
		if (ret) {
			dev_err(i2c_dev->dev, "set i2c scl cnt error\n");
			return ret;
		}
	}

	switch (i2c_dev->i2c_speed) {
	case I2C_SPEED_STD:
		mode_str = "Standard Mode";
		break;
	case I2C_SPEED_FAST:
	default:
		mode_str = "Fast Mode";
		break;
	}

	dev_dbg(i2c_dev->dev, "%s HCNT: %d, LCNT: %d\n", mode_str,
		i2c_dev->scl_hcnt, i2c_dev->scl_lcnt);

	return 0;
}

static int i2c_set_stuck_timeout(struct aic_i2c_dev *i2c_dev)
{
	unsigned long ic_clk;
	u32 timeout;

	ic_clk = clk_get_rate(i2c_dev->clk);
	if (!ic_clk) {
		dev_err(i2c_dev->dev, "get i2c clock rate failed\n");
		return -EINVAL;
	}
	/* Stuck timeout unit is one module clock cycle, set to 20 ms */
	timeout = DIV_ROUND_UP(ic_clk, 50);
	i2c_writel(i2c_dev, timeout, I2C_SDA_STUCK_TIMEOUT);
	i2c_writel(i2c_dev, timeout, I2C_SCL_STUCK_TIMEOUT);
	dev_dbg(i2c_dev->dev, "stuck timeout val: %u \n", timeout);

	return 0;
}

#ifdef CONFIG_I2C_ARTINCHIP_V20
static void i2c_dma_request(struct aic_i2c_dev *i2c_dev)
{
	struct aic_i2c_dma *dma;
	struct dma_slave_config dma_sconfig;
	struct device *dev = &i2c_dev->adap.dev;
	int ret;

	dma = devm_kzalloc(dev, sizeof(*dma), GFP_KERNEL);
	if (!dma)
		return;

	memset(&dma_sconfig, 0, sizeof(dma_sconfig));

	dma->chan_tx = dma_request_chan(dev, "tx");
	if (IS_ERR(dma->chan_tx)) {
		ret = PTR_ERR(dma->chan_tx);
		if (ret != -ENODEV && ret != -EPROBE_DEFER)
			dev_err(dev, "can't request DMA tx channel (%d)\n", ret);
		goto fail_al;
	}

	dma_sconfig.dst_addr = i2c_dev->mem_res->start + I2C_DATA_CMD;
	dma_sconfig.dst_addr_width = DMA_SLAVE_BUSWIDTH_2_BYTES;
	dma_sconfig.dst_maxburst = 1;
	dma_sconfig.direction = DMA_MEM_TO_DEV;
	ret = dmaengine_slave_config(dma->chan_tx, &dma_sconfig);
	if (ret < 0) {
		dev_err(dev, "can't configure tx channel (%d)\n", ret);
		goto fail_tx;
	}

	dma->tx_buf = dma_alloc_coherent(dma->chan_tx->device->dev, I2C_DMA_TX_BUFSZ,
					&dma->dma_tx_buf, GFP_KERNEL);
	if (!dma->tx_buf)
		goto fail_tx;

	dma->chan_rx = dma_request_chan(dev, "rx");
	if (IS_ERR(dma->chan_rx)) {
		ret = PTR_ERR(dma->chan_rx);
		if (ret != -ENODEV && ret != -EPROBE_DEFER)
			dev_err(dev, "can't request DMA rx channel (%d)\n", ret);
		goto fail_tx;
	}

	dma_sconfig.src_addr = i2c_dev->mem_res->start + I2C_DATA_CMD;
	dma_sconfig.src_addr_width = DMA_SLAVE_BUSWIDTH_2_BYTES;
	dma_sconfig.src_maxburst = 1;
	dma_sconfig.direction = DMA_DEV_TO_MEM;
	ret = dmaengine_slave_config(dma->chan_rx, &dma_sconfig);
	if (ret < 0) {
		dev_err(dev, "can't configure rx channel (%d)\n", ret);
		goto fail_rx;
	}

	dma->rx_buf = dma_alloc_coherent(dma->chan_rx->device->dev, I2C_DMA_RX_BUFSZ,
					&dma->dma_rx_buf, GFP_KERNEL);

	if (!dma->rx_buf)
		goto fail_rx;

	i2c_dev->dma = dma;
	i2c_dev->dma_flag = true;
	init_completion(&dma->cmd_complete);

	dev_info(dev, "using %s (tx) and %s (rx) for DMA transfers\n",
		 dma_chan_name(dma->chan_tx), dma_chan_name(dma->chan_rx));

	return;

fail_rx:
	if (dma->rx_buf) {
		dma_free_coherent(dma->chan_rx->device->dev,
				I2C_DMA_RX_BUFSZ, dma->rx_buf, dma->dma_rx_buf);
		dma->rx_buf = NULL;
	}
	dma_release_channel(dma->chan_rx);
fail_tx:
	if (dma->tx_buf) {
		dma_free_coherent(dma->chan_tx->device->dev,
				I2C_DMA_TX_BUFSZ, dma->tx_buf, dma->dma_tx_buf);
		dma->tx_buf = NULL;
	}
	if (dma->rx_buf) {
		dma_free_coherent(dma->chan_rx->device->dev, I2C_DMA_RX_BUFSZ,
				  dma->rx_buf, dma->dma_rx_buf);
		dma->rx_buf = NULL;
	}
	dma_release_channel(dma->chan_tx);
fail_al:
	devm_kfree(dev, dma);
	i2c_dev->dma = NULL;
	i2c_dev->dma_flag = false;
}

static void i2c_tx_dma_callback(void *arg)
{
	struct aic_i2c_dev *i2c_dev = (struct aic_i2c_dev *)arg;
	/* Disable i2c DMA transfer */
	i2c_writel(i2c_dev, 0, I2C_DMA_CR);
	/* non-last message: data queued, wake now; last message waits
	 * for STOP_DET so a NACK (if any) is already reflected
	 */
	if (!i2c_dev->is_last_message)
		complete(&i2c_dev->cmd_complete);
}

static void i2c_rx_dma_callback(void *arg)
{
	struct aic_i2c_dev *i2c_dev = (struct aic_i2c_dev *)arg;
	struct aic_i2c_dma *dma = i2c_dev->dma;

	for (int i = 0; i < i2c_dev->msg->len; i++)
		i2c_dev->msg->buf[i] = dma->rx_buf[i] & 0xff;
	/* Disable i2c DMA transfer */
	i2c_writel(i2c_dev, 0, I2C_DMA_CR);
	complete(&i2c_dev->cmd_complete);
}

static void i2c_dma_write_cmd_callback(void *arg)
{
	struct aic_i2c_dev *i2c_dev = (struct aic_i2c_dev *)arg;

	complete(&i2c_dev->dma->cmd_complete);
}

static int i2c_dma_write_data(struct aic_i2c_dev *i2c_dev)
{
	struct aic_i2c_dma *dma = i2c_dev->dma;
	struct dma_async_tx_descriptor *txdesc;
	struct device *dev = &i2c_dev->adap.dev;
	struct i2c_msg *msgs = i2c_dev->msg;

	dma->dma_len = msgs->len * 2;
	dma->dma_transfer_dir = DMA_MEM_TO_DEV;
	dma->dma_data_dir = DMA_TO_DEVICE;

	if (dma->dma_len / 2 > I2C_DMA_TX_BUFSZ) {
		dev_err(dev, "msgs len is too long,try to increase dma_tx_bufsz!\n");
		return -EINVAL;
	}

	for (int i = 0; i < msgs->len; i++)
		dma->tx_buf[i] = msgs->buf[i];

	/* non-first message: first byte needs REPEATED START */
	if (!i2c_dev->is_first_message)
		dma->tx_buf[0] |= I2C_DATA_CMD_RESTART;

	if (i2c_dev->is_last_message)
		dma->tx_buf[msgs->len - 1] |= I2C_DATA_CMD_STOP;

	txdesc = dmaengine_prep_slave_single(dma->chan_tx, dma->dma_tx_buf,
					dma->dma_len, dma->dma_transfer_dir,
					DMA_PREP_INTERRUPT | DMA_CTRL_ACK);
	if (!txdesc) {
		dev_err(dev, "Not able to get desc for DMA tx_xfer\n");
		goto err_desc;
	}

	txdesc->callback = i2c_tx_dma_callback;
	txdesc->callback_param = i2c_dev;
	if (dma_submit_error(dmaengine_submit(txdesc))) {
		dev_err(dev, "DMA tx submit failed\n");
		goto err_submit;
	}
	dma_async_issue_pending(dma->chan_tx);
	return 0;

err_submit:
	dmaengine_terminate_all(dma->chan_tx);
err_desc:
	return -EINVAL;
}

static int i2c_dma_send_read_cmd(struct aic_i2c_dev *i2c_dev)
{
	struct aic_i2c_dma *dma = i2c_dev->dma;
	struct dma_async_tx_descriptor *txdesc;
	struct device *dev = &i2c_dev->adap.dev;
	struct i2c_msg *msgs = i2c_dev->msg;

	dma->dma_len = msgs->len * 2;
	dma->dma_transfer_dir = DMA_MEM_TO_DEV;
	dma->dma_data_dir = DMA_TO_DEVICE;

	if (dma->dma_len / 2 > I2C_DMA_TX_BUFSZ) {
		dev_err(dev, "msgs len is too long,try to increase dma_tx_bufsz!\n");
		return -EINVAL;
	}

	for (int i = 0; i < msgs->len; i++)
		dma->tx_buf[i] = I2C_DATA_CMD_READ;

	/* non-first message: first byte needs REPEATED START */
	if (!i2c_dev->is_first_message)
		dma->tx_buf[0] |= I2C_DATA_CMD_RESTART;

	if (i2c_dev->is_last_message)
		dma->tx_buf[msgs->len - 1] |= I2C_DATA_CMD_STOP;

	txdesc = dmaengine_prep_slave_single(dma->chan_tx, dma->dma_tx_buf,
					dma->dma_len, dma->dma_transfer_dir,
					DMA_PREP_INTERRUPT | DMA_CTRL_ACK);
	if (!txdesc) {
		dev_err(dev, "Not able to get desc for DMA read cmd\n");
		goto err_desc;
	}

	txdesc->callback = i2c_dma_write_cmd_callback;
	txdesc->callback_param = i2c_dev;
	if (dma_submit_error(dmaengine_submit(txdesc))) {
		dev_err(dev, "DMA tx send cmd submit failed\n");
		goto err_submit;
	}
	dma_async_issue_pending(dma->chan_tx);
	return 0;

err_submit:
	dmaengine_terminate_all(dma->chan_tx);
err_desc:
	return -EINVAL;
}

static int i2c_dma_read_data(struct aic_i2c_dev *i2c_dev)
{
	struct aic_i2c_dma *dma = i2c_dev->dma;
	struct dma_async_tx_descriptor *rxdesc;
	struct device *dev = &i2c_dev->adap.dev;
	struct i2c_msg *msgs = i2c_dev->msg;
	unsigned long timeout;

	dma->dma_len = msgs->len * 2;
	dma->dma_transfer_dir = DMA_DEV_TO_MEM;
	dma->dma_data_dir = DMA_FROM_DEVICE;

	if (dma->dma_len / 2 > I2C_DMA_TX_BUFSZ) {
		dev_err(dev, "msgs len is too long,try to increase dma_rx_bufsz!\n");
		return -EINVAL;
	}

	rxdesc = dmaengine_prep_slave_single(dma->chan_rx, dma->dma_rx_buf,
					dma->dma_len, dma->dma_transfer_dir,
					DMA_PREP_INTERRUPT | DMA_CTRL_ACK);
	if (!rxdesc) {
		dev_err(dev, "Not able to get desc for DMA rx_xfer\n");
		goto err_desc;
	}

	rxdesc->callback = i2c_rx_dma_callback;
	rxdesc->callback_param = i2c_dev;
	if (dma_submit_error(dmaengine_submit(rxdesc))) {
		dev_err(dev, "DMA rx submit failed\n");
		goto err_submit;
	}

	reinit_completion(&dma->cmd_complete);
	i2c_dma_send_read_cmd(i2c_dev);

	timeout = wait_for_completion_timeout(&i2c_dev->dma->cmd_complete,
						i2c_dev->adap.timeout);
	if (!timeout) {
		dev_dbg(i2c_dev->dev, "tx write cmd timeout\n");
		/* Cmd not sent: terminate TX, and RX if already started */
		dmaengine_terminate_all(dma->chan_tx);
		dmaengine_terminate_all(dma->chan_rx);
		return -ETIMEDOUT;
	}

	/* TX_ABRT already happened; clean RX queue, error via msg_err */
	if (i2c_dev->msg_err) {
		dmaengine_terminate_all(dma->chan_rx);
		return 0;
	}

	/* Slave ACKed: RX is started by the RX_FULL ISR, return now */
	return 0;

err_submit:
	dmaengine_terminate_all(dma->chan_rx);
err_desc:
	return -EINVAL;
}

static void i2c_dma_xfer(struct aic_i2c_dev *i2c_dev)
{
	struct i2c_msg *msg = i2c_dev->msg;
	unsigned long timeout;
	int ret = 0;

	/* In case of detecting the bus which slave address is used. */
	/* The data transferred on I2C bus is: START ADDR Wr ACK STOP. */
	if (i2c_dev->msg_status == MSG_IDLE && msg->len == 0 &&
	    i2c_dev->is_first_message && i2c_dev->is_last_message) {
		u32 cmd = 0;

		cmd |= I2C_DATA_CMD_STOP;
		/* Write operation */
		i2c_writel(i2c_dev, cmd, I2C_DATA_CMD);
		complete(&i2c_dev->cmd_complete);
	} else {
		i2c_dev->msg_status = MSG_IN_PROCESS;

		if (msg->flags & I2C_M_RD)
			i2c_dma_read_data(i2c_dev);
		else
			i2c_dma_write_data(i2c_dev);
	}

	timeout = wait_for_completion_timeout(&i2c_dev->cmd_complete,
						i2c_dev->adap.timeout);

	if (!timeout) {
		dev_dbg(i2c_dev->dev, "message xfer timeout\n");
		ret = -ETIMEDOUT;
	}
}
#endif

static void i2c_init_master(struct aic_i2c_dev *i2c_dev)
{
	i2c_disable(i2c_dev);

	i2c_dev->master_cfg = I2C_ENABLE_MASTER_DISABLE_SLAVE |
			  I2C_CTL_RESTART_ENABLE |
			  /* Hold SCL while RX FIFO is full (read cmd first) */
			  I2C_CTL_RX_FIFO_FULL_HLD;

	/* Configure SCL hcnt, lcnt and speed mode */
	if (i2c_dev->i2c_speed == I2C_SPEED_STD) {
		i2c_writel(i2c_dev, i2c_dev->scl_hcnt, I2C_SS_SCL_HCNT);
		i2c_writel(i2c_dev, i2c_dev->scl_lcnt, I2C_SS_SCL_LCNT);
		i2c_dev->master_cfg |= I2C_CTL_SPEED_MODE_SS;
	} else {
		i2c_writel(i2c_dev, i2c_dev->scl_hcnt, I2C_FS_SCL_HCNT);
		i2c_writel(i2c_dev, i2c_dev->scl_lcnt, I2C_FS_SCL_LCNT);
		i2c_dev->master_cfg |= I2C_CTL_SPEED_MODE_FS;
	}

	/* Configure Tx/Rx FIFO */
	i2c_config_fifo_master(i2c_dev);
	/* Configure I2C as master */
	i2c_writel(i2c_dev, i2c_dev->master_cfg, I2C_CTL);
}

/* Set the slave address and transmission mode(7bit or 10bit)
 * before enable I2C module.
 */
static void i2c_xfer_init(struct aic_i2c_dev *i2c_dev)
{
	u32 ic_ctl;

	/* If the slave address is ten bit address, enable 10ADDR */
	ic_ctl = i2c_readl(i2c_dev, I2C_CTL);
	if (i2c_dev->msg->flags & I2C_M_TEN)
		ic_ctl |= I2C_CTL_10BIT_SELECT_MASTER;
	else
		ic_ctl &= ~I2C_CTL_10BIT_SELECT_MASTER;

	i2c_writel(i2c_dev, ic_ctl, I2C_CTL);

	/* Set the slave address */
	i2c_writel(i2c_dev, i2c_dev->msg->addr, I2C_TAR);
}

/*
 * Set the state of the message to its initial value before
 * each message transmission
 */
static void i2c_xfer_msg_init(struct aic_i2c_dev *i2c_dev)
{
	/* configure transfer status */
	i2c_dev->buf_write_idx = 0;
	i2c_dev->buf_read_idx = 0;
	i2c_dev->msg_err = 0;
	i2c_dev->abort_source = 0;
	i2c_dev->msg_status = MSG_IDLE;

	/* clear and enable interrupts */
	i2c_writel(i2c_dev, 0xFFFF, I2C_INTR_CLR);
#ifdef CONFIG_I2C_ARTINCHIP_V20
	if (i2c_dev->use_dma && i2c_dev->dma_flag) {
		i2c_disable_interrupts(i2c_dev);
		i2c_writel(i2c_dev, I2C_DMA_RXEN | I2C_DMA_TXEN, I2C_DMA_CR);
		i2c_writel(i2c_dev, I2C_TXFIFO_THRESHOLD, I2C_DMA_TDLR);
		i2c_writel(i2c_dev, I2C_RXFIFO_THRESHOLD, I2C_DMA_RDLR);

		if (i2c_dev->msg->flags & I2C_M_RD)
			/* read: RX_FULL event starts the RX DMA */
			i2c_writel(i2c_dev, I2C_INTR_TX_ABRT | I2C_INTR_RX_FULL, I2C_INTR_MASK);
		else
			/* write: STOP_DET signals bus done for last message */
			i2c_writel(i2c_dev,
				   I2C_INTR_TX_ABRT | I2C_INTR_STOP_DET,
				   I2C_INTR_MASK);

		i2c_dma_xfer(i2c_dev);
	} else {
		i2c_writel(i2c_dev, I2C_INTR_MASTER_MASK, I2C_INTR_MASK);
	}
#else
	i2c_writel(i2c_dev, I2C_INTR_MASTER_MASK, I2C_INTR_MASK);
#endif
}

static void i2c_handle_read(struct aic_i2c_dev *i2c_dev)
{
	struct i2c_msg *msg = i2c_dev->msg;
	int rx_valid;

	rx_valid = i2c_readl(i2c_dev, I2C_RXFLR);
	while (rx_valid--) {
		msg->buf[i2c_dev->buf_read_idx++] = i2c_readl(i2c_dev,
							I2C_DATA_CMD);
	}

	/* message transfer done if it is a read message */
	if (i2c_dev->buf_read_idx == msg->len) {
		i2c_disable_interrupts(i2c_dev);
		complete(&i2c_dev->cmd_complete);
	}
}

static void i2c_handle_write(struct aic_i2c_dev *i2c_dev)
{
	struct i2c_msg *msg = i2c_dev->msg;
	int rx_valid, tx_valid, buf_len;
	u32 intr_mask = I2C_INTR_MASTER_MASK;

	/* In case of detecting the bus which slave address is used. */
	/* The data transferred on I2C bus is: START ADDR Wr ACK STOP. */
	if (i2c_dev->msg_status == MSG_IDLE && msg->len == 0 &&
	    i2c_dev->is_first_message && i2c_dev->is_last_message) {
		u32 cmd = 0;

		cmd |= I2C_DATA_CMD_STOP;
		/* Write operation */
		i2c_writel(i2c_dev, cmd, I2C_DATA_CMD);
		i2c_disable_interrupts(i2c_dev);
		complete(&i2c_dev->cmd_complete);
	}

	i2c_dev->msg_status = MSG_IN_PROCESS;
	rx_valid = I2C_FIFO_DEPTH - i2c_readl(i2c_dev, I2C_RXFLR);
	tx_valid = I2C_FIFO_DEPTH - i2c_readl(i2c_dev, I2C_TXFLR);
	buf_len = msg->len - i2c_dev->buf_write_idx;

	while (buf_len > 0 && rx_valid > 0 && tx_valid > 0) {
		u32 cmd = 0;

		if (buf_len == 1 && i2c_dev->is_last_message)
			cmd |= I2C_DATA_CMD_STOP;

		if (!i2c_dev->is_first_message && !i2c_dev->buf_write_idx)
			cmd |= I2C_DATA_CMD_RESTART;

		if (msg->flags & I2C_M_RD) {
			/* Read operation, I2C read one byte when you set
			 * CMD bit to 1 in I2C_DATA_CMD register. Slave receive
			 * ACK signal and transmit next byte data when you
			 * set CMD bit to 1 in I2C_DATA_CMD register.
			 */
			i2c_writel(i2c_dev, cmd | I2C_DATA_CMD_READ,
					I2C_DATA_CMD);
			rx_valid--;
		} else {
			/* Write operation */
			i2c_writel(i2c_dev,
				cmd | msg->buf[i2c_dev->buf_write_idx],
				I2C_DATA_CMD);
		}

		i2c_dev->buf_write_idx++;
		tx_valid--;
		buf_len--;
		if (i2c_dev->buf_write_idx == msg->len) {
			intr_mask &= ~I2C_INTR_TX_EMPTY;
			i2c_writel(i2c_dev, intr_mask, I2C_INTR_MASK);
			/* message transfer done if it is a write message */
			if (!(msg->flags & I2C_M_RD) && !i2c_dev->is_last_message) {
				i2c_disable_interrupts(i2c_dev);
				complete(&i2c_dev->cmd_complete);
			}
		}
	}
}

static int i2c_xfer_msg(struct aic_i2c_dev *i2c_dev, struct i2c_msg *msg,
			bool is_first, bool is_last)
{
	unsigned long timeout;
	int ret = 0;

	i2c_dev->msg = msg;
	i2c_dev->is_first_message = is_first;
	i2c_dev->is_last_message = is_last;

	reinit_completion(&i2c_dev->cmd_complete);

	if (is_first) {
		i2c_xfer_init(i2c_dev);
		/* Enable the adapter */
		i2c_enable(i2c_dev);

		ret = i2c_wait_bus_free(i2c_dev);
		if (ret)
			return ret;
	}

	i2c_xfer_msg_init(i2c_dev);
#ifdef CONFIG_I2C_ARTINCHIP_V20
	if (!i2c_dev->use_dma || !i2c_dev->dma_flag) {
		timeout = wait_for_completion_timeout(&i2c_dev->cmd_complete,
							i2c_dev->adap.timeout);
		if (!timeout) {
			dev_dbg(i2c_dev->dev, "message xfer timeout\n");
			ret = -ETIMEDOUT;
		}
	} else {
		/* DMA path waits in i2c_dma_xfer(); enter NACK check */
		timeout = 1;
	}
#else
	timeout = wait_for_completion_timeout(&i2c_dev->cmd_complete,
						i2c_dev->adap.timeout);

	if (!timeout) {
		dev_dbg(i2c_dev->dev, "message xfer timeout\n");
		ret = -ETIMEDOUT;
	}
#endif

	/* Because you need to send restart between different messages,
	 * So, disable I2C module between messages is prohibited
	 */

	if (i2c_dev->msg_err) {
		if (i2c_dev->msg_err & I2C_INTR_ERROR_ABRT)
			ret = i2c_handle_tx_abort(i2c_dev);
		else
			ret = -EIO;
	} else if (timeout) {
			if (msg->flags & I2C_M_RD) {
				/* Read operation */
			} else {
				i2c_dev->abort_source = i2c_readl(i2c_dev, I2C_TX_ABRT_SOURCE);
				/* Check for NACK */
				if (i2c_dev->abort_source & I2C_TX_ABRT_NOACK) {
					i2c_dev->msg_err |= I2C_INTR_ERROR_ABRT;
					ret = i2c_handle_tx_abort(i2c_dev);
				}
			}
	}

	return ret;
}

static int i2c_xfer(struct i2c_adapter *i2c_adap, struct i2c_msg msgs[],
		int num)
{
	struct aic_i2c_dev *i2c_dev = i2c_get_adapdata(i2c_adap);
	int ret = 0, i;

	pm_runtime_get_sync(i2c_dev->dev);

	for (i = 0; i < num && !ret; i++)
		ret = i2c_xfer_msg(i2c_dev, &msgs[i], i == 0, i == (num -1));

	/* Because you can only set the address mode when I2C disabled,
	 * so you must disable I2C after each transfer
	 */
	i2c_disable(i2c_dev);

	pm_runtime_mark_last_busy(i2c_dev->dev);
	pm_runtime_put_autosuspend(i2c_dev->dev);

	return (ret < 0) ? ret : num;
}

static irqreturn_t i2c_isr(int irqno, void *dev_id)
{
	struct aic_i2c_dev *i2c_dev = dev_id;
	u32 intr_stat;

	intr_stat = i2c_readl(i2c_dev, I2C_INTR_CLR);
	/* clear all interrupt flags */
	i2c_writel(i2c_dev, 0xFFFF, I2C_INTR_CLR);

#ifdef CONFIG_I2C_ARTINCHIP_V20
	if (intr_stat & I2C_INTR_TX_ABRT && i2c_dev->dma_flag && i2c_dev->use_dma) {

		i2c_dev->msg_err |= I2C_INTR_ERROR_ABRT;
		i2c_dev->abort_source = i2c_readl(i2c_dev, I2C_TX_ABRT_SOURCE);
		if (i2c_dev->msg->flags & I2C_M_RD) {
			dmaengine_terminate_all(i2c_dev->dma->chan_rx);
			dmaengine_terminate_all(i2c_dev->dma->chan_tx);
			/* wake dma->cmd_complete so read_data returns now */
			complete(&i2c_dev->dma->cmd_complete);
		} else {
			dmaengine_terminate_all(i2c_dev->dma->chan_tx);
		}
		i2c_disable_interrupts(i2c_dev);
		complete(&i2c_dev->cmd_complete);
		return IRQ_HANDLED;
	}

	if (intr_stat & I2C_INTR_RX_FULL && i2c_dev->dma_flag &&
	    i2c_dev->use_dma && (i2c_dev->msg->flags & I2C_M_RD)) {
		/* First byte arrived = slave ACKed; start RX DMA once */
		dma_async_issue_pending(i2c_dev->dma->chan_rx);
		i2c_writel(i2c_dev, I2C_INTR_TX_ABRT, I2C_INTR_MASK);
		return IRQ_HANDLED;
	}
#endif
	if (intr_stat & I2C_INTR_TX_ABRT) {
		i2c_dev->msg_err |= I2C_INTR_ERROR_ABRT;
		i2c_dev->abort_source = i2c_readl(i2c_dev, I2C_TX_ABRT_SOURCE);
		goto tx_aborted;
	}

	if (intr_stat & (I2C_INTR_RX_OVER | I2C_INTR_RX_UNDER |
			I2C_INTR_TX_OVER)) {
		i2c_dev->msg_err |= I2C_INTR_ERROR_TX_RX;
		goto tx_aborted;
	}

	if (intr_stat & I2C_INTR_RX_FULL)
		i2c_handle_read(i2c_dev);

	if (intr_stat & I2C_INTR_TX_EMPTY)
		i2c_handle_write(i2c_dev);

tx_aborted:
	if (intr_stat & (I2C_INTR_TX_ABRT | I2C_INTR_STOP_DET |
			 I2C_INTR_RX_OVER | I2C_INTR_RX_UNDER |
			 I2C_INTR_TX_OVER)) {
		i2c_disable_interrupts(i2c_dev);
		complete(&i2c_dev->cmd_complete);
	}

	return IRQ_HANDLED;
}

static u32 i2c_func(struct i2c_adapter *adap)
{
	return I2C_FUNC_I2C | I2C_FUNC_SMBUS_EMUL;
}

static const struct i2c_algorithm i2c_algo = {
	.master_xfer = i2c_xfer,
	.functionality = i2c_func,
};

int i2c_probe_master(struct aic_i2c_dev *i2c_dev)
{
	struct i2c_adapter *adap = &i2c_dev->adap;
	int ret, cmd;

	ret = i2c_set_timmings_master(i2c_dev);
	if (ret)
		return ret;

	i2c_init_master(i2c_dev);

	snprintf(adap->name, sizeof(adap->name), "ArtInChip I2C adapter");

	if (!i2c_dev->enabled) {
		init_completion(&i2c_dev->cmd_complete);
		adap->retries = 3;
		adap->algo = &i2c_algo;
		i2c_set_adapdata(adap, i2c_dev);
	}

	/* disable all interrupt and clear interrupt flags */
	i2c_disable_interrupts(i2c_dev);
	i2c_writel(i2c_dev, 0xFFFF, I2C_INTR_CLR);

	/* Enable SDA &SCL Stuck Timeout Restore */
	cmd = i2c_readl(i2c_dev, I2C_CTL);
	i2c_writel(i2c_dev, I2C_CTL_BUS_CLEAR_FEATURE | cmd, I2C_CTL);

	cmd = i2c_readl(i2c_dev, I2C_ENABLE);
	i2c_writel(i2c_dev, I2C_SDA_STUCK_RECOVERY_ENABLE | cmd, I2C_ENABLE);
	msleep(1);

	/* Set I2C SDA & SCL stuck timeout  */
	ret = i2c_set_stuck_timeout(i2c_dev);
	if (ret)
		return ret;

	if (!i2c_dev->enabled) {
		ret = devm_request_irq(i2c_dev->dev, i2c_dev->irq, i2c_isr, 0,
					dev_name(i2c_dev->dev), i2c_dev);
		if (ret) {
			dev_err(i2c_dev->dev, "failed to request irq %i: %d\n",
				i2c_dev->irq, ret);
			return ret;
		}

		ret = i2c_add_numbered_adapter(adap);
		if (ret)
			dev_err(i2c_dev->dev, "failure adding adapter: %d\n", ret);
	}

#ifdef CONFIG_I2C_ARTINCHIP_V20
	if (i2c_dev->use_dma && !i2c_dev->dma_flag)
		i2c_dma_request(i2c_dev);
#endif

	return ret;
}
EXPORT_SYMBOL_GPL(i2c_probe_master);

MODULE_DESCRIPTION("ArtInChip I2C bus master adapter");
MODULE_LICENSE("GPL");
