// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Copyright (C) 2020-2023 ArtInChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#include <linux/cdev.h>
#include <linux/err.h>
#include <linux/fs.h>
#include <linux/io.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/of_irq.h>
#include <linux/platform_device.h>
#include <linux/poll.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/uaccess.h>

#include <linux/rpmsg_aic.h>

#include "artinchip-mailbox-hal.h"

#define MBOX_CHAR_DEV_NAME	"aic-mbox-char"
#define MBOX_CHAR_DEV_NUM	3
#define MBOX_BYTES_PER_LINE	16
#define MBOX_HEXDUMP_LINE_LEN	((MBOX_BYTES_PER_LINE * 4) + 2)
#define MBOX_HEXDUMP_MAX_LEN	(MBOX_HEXDUMP_LINE_LEN *		\
				 (MBOX_MAX_DAT_LEN / MBOX_BYTES_PER_LINE))

#define cdev_to_mdev(i_cdev) container_of(i_cdev, struct mbox_char_dev, cdev)

static dev_t mbox_char_major;
static struct class *mbox_char_class;
static DEFINE_IDA(mbox_char_minor_ida);

struct mbox_char_dev {
	void __iomem		*regs;
	struct device		dev;
	struct cdev		cdev;
	int 			recv_buf[MBOX_MAX_DAT_LEN];
	spinlock_t		lock;
	wait_queue_head_t	waitq;
	bool			last_tx_done;
	bool			enabled;
	bool			data_ready;
	u32			version;
};

static ssize_t mbox_char_msg_write(struct file *filp,
				   const char __user *userbuf,
				   size_t count, loff_t *ppos)
{
	struct mbox_char_dev *mdev = filp->private_data;
	u32 buf[MBOX_MAX_DAT_LEN] = {0};
	int ret, last;

	if (count % 4)
		dev_warn(&mdev->dev, "Message length %zd is not 4 aligned!",
			 count);

	if (count > MBOX_MAX_DAT_LEN * 4) {
		dev_err(&mdev->dev, "Message length %zd greater than %d\n",
			count, MBOX_MAX_DAT_LEN * 4);
		return -EINVAL;
	}

#if MBOX_CHECK_TX_DONE
	if (!mdev->last_tx_done) {
		dev_warn(&mdev->dev, "The mailbox is busy now! %d\n",
			 aic_mbox_txfifo_cnt(mdev->regs));
		return -EBUSY;
	}
#endif

	ret = copy_from_user(buf, userbuf, count);
	if (ret)
		return -EFAULT;

	last = count / 4 - 1;
	aic_mbox_wr(mdev->regs, buf, last);
	aic_mbox_wr_cmp(mdev->regs, buf[last]);
	mdev->last_tx_done = 0;
	return count;
}

static bool mbox_char_msg_data_ready(struct mbox_char_dev *mdev)
{
	bool data_ready;
	unsigned long flags;

	spin_lock_irqsave(&mdev->lock, flags);
	data_ready = mdev->data_ready;
	spin_unlock_irqrestore(&mdev->lock, flags);

	return data_ready;
}

static ssize_t mbox_char_msg_read(struct file *filp, char __user *userbuf,
				      size_t count, loff_t *ppos)
{
	struct mbox_char_dev *mdev = filp->private_data;
	char *touser = (char *)mdev->recv_buf;
	int ret;
	unsigned long flags;

	DECLARE_WAITQUEUE(wait, current);
	add_wait_queue(&mdev->waitq, &wait);
	do {
		__set_current_state(TASK_INTERRUPTIBLE);

		if (mbox_char_msg_data_ready(mdev))
			break;

		if (filp->f_flags & O_NONBLOCK) {
			ret = -EAGAIN;
			goto waitq_err;
		}

		if (signal_pending(current)) {
			ret = -ERESTARTSYS;
			goto waitq_err;
		}
		schedule();

	} while (1);

	spin_lock_irqsave(&mdev->lock, flags);
	*ppos = 0;
	ret = simple_read_from_buffer(userbuf, count, ppos, touser,
				      MBOX_HEXDUMP_MAX_LEN * 4);

	memset(mdev->recv_buf, 0, MBOX_MAX_DAT_LEN * 4);
	spin_unlock_irqrestore(&mdev->lock, flags);

	mdev->data_ready = false;

waitq_err:
	__set_current_state(TASK_RUNNING);
	remove_wait_queue(&mdev->waitq, &wait);
	return ret;
}

static __poll_t
mbox_char_msg_poll(struct file *filp, struct poll_table_struct *wait)
{
	struct mbox_char_dev *mdev = filp->private_data;

	poll_wait(filp, &mdev->waitq, wait);

	if (mbox_char_msg_data_ready(mdev))
		return EPOLLIN | EPOLLRDNORM;
	return 0;
}

static int mbox_char_open(struct inode *inode, struct file *filp)
{
	struct mbox_char_dev *mdev = cdev_to_mdev(inode->i_cdev);
	struct device *dev = &mdev->dev;

	get_device(dev);

	aic_mbox_int_all_en(mdev->regs, 1);
	mdev->last_tx_done = 1;
	filp->private_data = mdev;
	mdev->enabled = true;
	return 0;
}

static int rpmsg_eptdev_release(struct inode *inode, struct file *filp)
{
	struct mbox_char_dev *mdev = cdev_to_mdev(inode->i_cdev);
	struct device *dev = &mdev->dev;

	aic_mbox_int_all_en(mdev->regs, 0);

	mdev->enabled = false;
	put_device(dev);
	return 0;
}

static const struct file_operations mbox_char_fops = {
	.owner	 = THIS_MODULE,
	.open	 = mbox_char_open,
	.release = rpmsg_eptdev_release,
	.read	 = mbox_char_msg_read,
	.write	 = mbox_char_msg_write,
	.poll	 = mbox_char_msg_poll,
};

static irqreturn_t mbox_char_isr(int irq, void *dev_id)
{
	struct mbox_char_dev *mdev = dev_id;
	struct device *dev = &mdev->dev;
	static u32 index;
	u32 cnt, *data = mdev->recv_buf;
	u32 sta = aic_mbox_int_sta(mdev->regs);

	if (mdev->version == 0x100)
		aic_mbox_int_clr(mdev->regs, sta);

	dev_dbg(&mdev->dev, "IRQ status: 0x%x\n", sta);
	if (!aic_mbox_int_sta_is_cared(sta))
		goto handled;

	if (aic_mbox_int_sta_is_rx_cmp(sta)) {
		dev_dbg(dev, "Peer had received data\n");
#if MBOX_CHECK_TX_DONE
		spin_lock(&mdev->lock);
		mdev->last_tx_done = 1;
		spin_unlock(&mdev->lock);
#endif
	}

	if (aic_mbox_int_sta_is_rx_uf(sta)) {
		dev_err(dev, "RxFIFO is underflow!\n");
		aic_mbox_rxfifo_rst(mdev->regs);
		goto handled;
	}

	if (aic_mbox_int_sta_is_rx_full(sta) | aic_mbox_int_sta_is_tx_cmp(sta)) {
		cnt = aic_mbox_rxfifo_cnt(mdev->regs);
		if (!cnt) {
			dev_warn(dev, "No data in FIFO!\n");
			goto handled;
		}
		if (index + cnt > MBOX_MAX_DAT_LEN) {
			dev_err(dev, "Recv %d+%d Word, but no CMP!\n", index, cnt);
			cnt = MBOX_MAX_DAT_LEN - index;
		}
		spin_lock(&mdev->lock);
		if (cnt > 1) {
			aic_mbox_rd(mdev->regs, &data[index], cnt - 1);
			index += cnt - 1;
		}

		if (aic_mbox_int_sta_is_tx_cmp(sta)) {
			data[index] = aic_mbox_rd_cmp(mdev->regs);
			mdev->data_ready = true;
			index = 0;
		}
		spin_unlock(&mdev->lock);

		wake_up_interruptible(&mdev->waitq);
		dev_dbg(dev, "Recv %d Word, index %d, data[0] %#x\n",
			cnt, index, data[0]);
		goto handled;
	}

	if (aic_mbox_int_sta_is_tx_of(sta)) {
		dev_err(dev, "TxFIFO is overflow!\n");
		goto handled;
	}

	if (aic_mbox_int_sta_is_tx_full(sta)) {
		dev_dbg(dev, "TxFIFO is full!\n");
		goto handled;
	}

handled:
	if (mdev->version > 0x100)
		aic_mbox_int_clr(mdev->regs, sta);
	return IRQ_HANDLED;
}

static int mbox_char_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct mbox_char_dev *mdev;
	int ret = 0;

	mdev = devm_kzalloc(dev, sizeof(*mdev), GFP_KERNEL);
	if (!mdev)
		return -ENOMEM;

	mdev->regs = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(mdev->regs)) {
		ret = PTR_ERR(mdev->regs);
		dev_err(dev, "Failed to map register: %d\n", ret);
		return -EINVAL;
	}
	mdev->version = aic_mbox_version(mdev->regs);

	spin_lock_init(&mdev->lock);
	init_waitqueue_head(&mdev->waitq);

	ret = devm_request_irq(dev, irq_of_parse_and_map(dev->of_node, 0),
			       mbox_char_isr, 0, dev_name(dev), mdev);
	if (ret) {
		dev_err(dev, "Failed to register IRQ handler: %d\n", ret);
		return -EINVAL;
	}

	device_initialize(&mdev->dev);
	mbox_char_class = class_create("mbox_char");
	if (IS_ERR(mbox_char_class)) {
		dev_err(dev, "Failed to create mbox_char class\n");
		return PTR_ERR(mbox_char_class);
	}
	mdev->dev.parent = dev;
	mdev->dev.class = mbox_char_class;
	dev_set_drvdata(mdev->dev.parent, mdev);

	ret = alloc_chrdev_region(&mbox_char_major, 0, MBOX_CHAR_DEV_NUM,
				  MBOX_CHAR_DEV_NAME);
	if (ret < 0) {
		pr_err("failed to allocate char dev region\n");
		return -ENODEV;
	}
	cdev_init(&mdev->cdev, &mbox_char_fops);
	mdev->cdev.owner = THIS_MODULE;

	ret = ida_simple_get(&mbox_char_minor_ida, 0, MBOX_CHAR_DEV_NUM,
			     GFP_KERNEL);
	if (ret < 0)
		goto free_cdev;
	mdev->dev.devt = MKDEV(MAJOR(mbox_char_major), ret);
	mdev->dev.id = ret;
	dev_set_name(&mdev->dev, "mbox%d", ret);
	ret = cdev_device_add(&mdev->cdev, &mdev->dev);
	if (ret)
		goto free_ida;

	dev_info(dev, "ArtInChip Mailbox Agent loaded\n");
	return 0;

free_ida:
	ida_simple_remove(&mbox_char_minor_ida, dev->id);
free_cdev:
	unregister_chrdev_region(mbox_char_major, MBOX_CHAR_DEV_NUM);
	return -1;
}

static int mbox_char_remove(struct platform_device *pdev)
{
	struct mbox_char_dev *mdev = platform_get_drvdata(pdev);

	ida_simple_remove(&mbox_char_minor_ida, MINOR(mdev->dev.devt));
	unregister_chrdev_region(mbox_char_major, MBOX_CHAR_DEV_NUM);
	class_destroy(mbox_char_class);

	return 0;
}

static const struct of_device_id mbox_char_match[] = {
	{ .compatible = "artinchip,aic-mbox-char-v1.0" },
	{},
};
MODULE_DEVICE_TABLE(of, mbox_char_match);

#ifdef CONFIG_PM
static int mbox_char_pm_suspend(struct device *dev)
{
	struct mbox_char_dev *mbox = dev_get_drvdata(dev);

	if (mbox && mbox->enabled) {
		aic_mbox_int_all_en(mbox->regs, 0);
		aic_mbox_int_clr(mbox->regs, aic_mbox_int_sta(mbox->regs));
	}
	return 0;
}

static int mbox_char_pm_resume(struct device *dev)
{
	struct mbox_char_dev *mbox = dev_get_drvdata(dev);

	if (mbox && mbox->enabled)
		aic_mbox_int_all_en(mbox->regs, 1);
	return 0;
}

static SIMPLE_DEV_PM_OPS(mbox_char_pm_ops,
			 mbox_char_pm_suspend, mbox_char_pm_resume);
#endif

static struct platform_driver mbox_char_driver = {
	.driver = {
		.name = MBOX_CHAR_DEV_NAME,
		.of_match_table = mbox_char_match,
#ifdef CONFIG_PM
		.pm = &mbox_char_pm_ops,
#endif
	},
	.probe  = mbox_char_probe,
	.remove = mbox_char_remove,
};
module_platform_driver(mbox_char_driver);
