// SPDX-License-Identifier: GPL-2.0-only
/*
 * Thermal Sensor driver of ArtInChip SoC
 *
 * Copyright (C) 2020-2023 ArtInChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#include <linux/clk.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/kernel.h>
#include <linux/mailbox_controller.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_irq.h>
#include <linux/platform_device.h>
#include <linux/reset.h>
#include <linux/spinlock.h>
#include <linux/pm.h>

#include "artinchip-mailbox-hal.h"

#define AIC_MBOX_NAME		"aic-mbox"

#define mbox_err(...)		dev_err((mbox)->controller.dev, __VA_ARGS__)
#define mbox_warn(...)		dev_warn((mbox)->controller.dev, __VA_ARGS__)
#define mbox_info(...)		dev_info((mbox)->controller.dev, __VA_ARGS__)
#define mbox_dbg(...)		dev_dbg((mbox)->controller.dev, __VA_ARGS__)

struct aic_mbox {
	struct mbox_controller controller;
	spinlock_t lock;
	u32 last_tx_done;
	bool enabled;
	void __iomem *regs;
	u32 version;
};

static inline int channel_number(struct mbox_chan *chan)
{
	return chan - chan->mbox->chans;
}

static inline struct aic_mbox *to_aic_mbox(struct mbox_chan *chan)
{
	return chan->con_priv;
}

static bool aic_mbox_peek_data(struct mbox_chan *chan)
{
	struct aic_mbox *mbox = to_aic_mbox(chan);

	return aic_mbox_rxfifo_cnt(mbox->regs);
}

static irqreturn_t aic_mbox_isr(int irq, void *dev_id)
{
	struct aic_mbox *mbox = dev_id;
	struct mbox_chan *chan = mbox->controller.chans;
	u32 cnt, data[MBOX_MAX_DAT_LEN] = {0};
	u32 sta = aic_mbox_int_sta(mbox->regs);

	if (mbox->version == 0x100)
		aic_mbox_int_clr(mbox->regs, sta);

	mbox_dbg("IRQ status: 0x%x\n", sta);
	if (!aic_mbox_int_sta_is_cared(sta))
		goto handled;

	if (aic_mbox_int_sta_is_rx_cmp(sta)) {
		mbox_dbg("Peer had received data\n");
#if MBOX_CHECK_TX_DONE
		spin_lock(&mbox->lock);
		mbox->last_tx_done = 1;
		spin_unlock(&mbox->lock);
		mbox_chan_txdone(chan, 0);
#endif
	}

	if (aic_mbox_int_sta_is_rx_uf(sta)) {
		mbox_err("RxFIFO is underflow!\n");
		aic_mbox_rxfifo_rst(mbox->regs);
		/* wake on reset */
		mbox_chan_received_data(chan, data);
		goto handled;
	}

	if (aic_mbox_int_sta_is_rx_full(sta)
	    | aic_mbox_int_sta_is_tx_cmp(sta)) {
		cnt = aic_mbox_rxfifo_cnt(mbox->regs);
		if (!cnt) {
			mbox_warn("No data in FIFO!\n");
			/* no data: wake */
			mbox_chan_received_data(chan, data);
			goto handled;
		}
		if (cnt > MBOX_MAX_DAT_LEN) {
			mbox_err("Data length %d is too long\n", cnt);
			cnt = MBOX_MAX_DAT_LEN;
		}
		if (cnt > 1) {
			/* keep newest */
			mbox_dbg("RxFIFO discard %d data\n", cnt - 1);
			aic_mbox_rd(mbox->regs, data, cnt - 1);
		}

		if (aic_mbox_int_sta_is_tx_cmp(sta)) {
			data[cnt - 1] = aic_mbox_rd_cmp(mbox->regs);
			mbox_dbg("Recv len %d Word from vector 0x%x\n",
				 cnt, data[cnt - 1]);
		}

		mbox_chan_received_data(chan, &data[cnt - 1]);
		goto handled;
	}

	if (aic_mbox_int_sta_is_tx_of(sta)) {
		mbox_err("TxFIFO is overflow!\n");
		goto handled;
	}
	if (aic_mbox_int_sta_is_tx_full(sta)) {
		mbox_dbg("TxFIFO is full!\n");
		goto handled;
	}

handled:
	if (mbox->version > 0x100)
		aic_mbox_int_clr(mbox->regs, sta);
	return IRQ_HANDLED;
}

static int aic_mbox_send_data(struct mbox_chan *chan, void *data)
{
	struct aic_mbox *mbox = to_aic_mbox(chan);
	u32 msg = *(u32 *)data;
	unsigned long flags;

	if (!mbox->last_tx_done) {
		mbox_warn("The mailbox is busy now!\n");
		return -EAGAIN;
	}

	spin_lock_irqsave(&mbox->lock, flags);
	aic_mbox_wr_cmp(mbox->regs, msg);
#if MBOX_CHECK_TX_DONE
	mbox->last_tx_done = 0;
#endif
	spin_unlock_irqrestore(&mbox->lock, flags);

	mbox_dbg("Sent 0x%08x\n", msg);

	return 0;
}

static int aic_mbox_startup(struct mbox_chan *chan)
{
	struct aic_mbox *mbox = to_aic_mbox(chan);
	unsigned long flags;

	spin_lock_irqsave(&mbox->lock, flags);
	aic_mbox_rxfifo_rst(mbox->regs);
	aic_mbox_int_all_en(mbox->regs, 1);
	spin_unlock_irqrestore(&mbox->lock, flags);

	mbox->enabled = true;
	mbox_dbg("Startup\n");
	return 0;
}

static void aic_mbox_shutdown(struct mbox_chan *chan)
{
	struct aic_mbox *mbox = to_aic_mbox(chan);
	unsigned long flags;

	spin_lock_irqsave(&mbox->lock, flags);
	aic_mbox_int_all_en(mbox->regs, 0);
	aic_mbox_rxfifo_rst(mbox->regs);
	spin_unlock_irqrestore(&mbox->lock, flags);

	mbox->enabled = false;
	mbox_dbg("Shutdown\n");
}

static bool aic_mbox_last_tx_done(struct mbox_chan *chan)
{
	struct aic_mbox *mbox = to_aic_mbox(chan);

	return mbox->last_tx_done;
}

static const struct mbox_chan_ops aic_mbox_chan_ops = {
	.send_data    = aic_mbox_send_data,
	.startup      = aic_mbox_startup,
	.shutdown     = aic_mbox_shutdown,
	.last_tx_done = aic_mbox_last_tx_done,
	.peek_data    = aic_mbox_peek_data,
};

static int aic_mbox_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct mbox_chan *chans;
	struct aic_mbox *mbox;
	int ret;

	mbox = devm_kzalloc(dev, sizeof(struct aic_mbox), GFP_KERNEL);
	if (!mbox)
		return -ENOMEM;

	chans = devm_kcalloc(dev, MBOX_CH_NUM, sizeof(*chans), GFP_KERNEL);
	if (!chans)
		return -ENOMEM;

	/* Only have one channel */
	chans->con_priv = mbox;

	mbox->regs = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(mbox->regs)) {
		ret = PTR_ERR(mbox->regs);
		dev_err(dev, "Failed to map register: %d\n", ret);
		goto err_disable_unprepare;
	}

	aic_mbox_int_all_en(mbox->regs, 0);
	mbox->last_tx_done = 1;
	mbox->version = aic_mbox_version(mbox->regs);

	spin_lock_init(&mbox->lock);

	/* before irq */
	mbox->controller.dev           = dev;
	mbox->controller.ops           = &aic_mbox_chan_ops;
	mbox->controller.chans         = chans;
	mbox->controller.num_chans     = MBOX_CH_NUM;
	mbox->controller.txpoll_period = 5;
#if MBOX_CHECK_TX_DONE
	mbox->controller.txdone_irq    = true;
	mbox->controller.txdone_poll   = false;
	dev_info(dev, "Need check the TX done event.\n");
#else
	mbox->controller.txdone_irq    = false;
	mbox->controller.txdone_poll   = true;
#endif

	ret = devm_request_irq(dev, irq_of_parse_and_map(dev->of_node, 0),
			       aic_mbox_isr, 0, dev_name(dev), mbox);
	if (ret) {
		dev_err(dev, "Failed to register IRQ handler: %d\n", ret);
		goto err_disable_unprepare;
	}

	platform_set_drvdata(pdev, mbox);

	ret = mbox_controller_register(&mbox->controller);
	if (ret) {
		dev_err(dev, "Failed to register controller: %d\n", ret);
		goto err_disable_unprepare;
	}
	dev_info(dev, "ArtInChip Mailbox loaded.\n");

	return 0;

err_disable_unprepare:

	return ret;
}

static int aic_mbox_remove(struct platform_device *pdev)
{
	struct aic_mbox *mbox = platform_get_drvdata(pdev);

	mbox_controller_unregister(&mbox->controller);

	return 0;
}

static const struct of_device_id aic_mbox_of_match[] = {
	{ .compatible = "artinchip,aic-mailbox-v1.0", },
	{},
};
MODULE_DEVICE_TABLE(of, aic_mbox_of_match);

#ifdef CONFIG_PM
static int aic_mbox_pm_suspend(struct device *dev)
{
	struct aic_mbox *mbox = dev_get_drvdata(dev);

	if (mbox && mbox->enabled) {
		aic_mbox_int_all_en(mbox->regs, 0);
		aic_mbox_int_clr(mbox->regs, aic_mbox_int_sta(mbox->regs));
	}
	return 0;
}

static int aic_mbox_pm_resume(struct device *dev)
{
	struct aic_mbox *mbox = dev_get_drvdata(dev);

	if (mbox && mbox->enabled)
		aic_mbox_int_all_en(mbox->regs, 1);
	return 0;
}

static SIMPLE_DEV_PM_OPS(aic_mbox_pm_ops,
			 aic_mbox_pm_suspend, aic_mbox_pm_resume);
#endif

static struct platform_driver aic_mbox_driver = {
	.driver = {
		.name = AIC_MBOX_NAME,
		.of_match_table = aic_mbox_of_match,
#ifdef CONFIG_PM
		.pm = &aic_mbox_pm_ops,
#endif
	},
	.probe  = aic_mbox_probe,
	.remove = aic_mbox_remove,
};
module_platform_driver(aic_mbox_driver);
