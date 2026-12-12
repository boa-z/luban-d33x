// SPDX-License-Identifier: GPL-2.0-only
/*
 * Remote processor driver of ArtInChip SoC
 *
 * Copyright (C) 2020-2023 ArtInChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#include <linux/arm-smccc.h>
#include <linux/dma-mapping.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/mailbox_client.h>
#include <linux/mailbox_controller.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/of_address.h>
#include <linux/of_device.h>
#include <linux/of_reserved_mem.h>
#include <linux/pm_wakeirq.h>
#include <linux/regmap.h>
#include <linux/remoteproc.h>
#include <linux/reset.h>
#include <linux/slab.h>
#include <linux/workqueue.h>

#include <uapi/linux/virtio_ids.h>

#include "remoteproc_internal.h"

#define AIC_RPROC_NAME		"aic-rproc"

#define RSC_TBL_SIZE		128

/* 4KB, it's mandatory for Linux */
#define AIC_VRING_ALIGN		0x1000
#define AIC_VRING_NUM		2
/* match rtss */
#define AIC_VRING_MSG_NUM	32
#define AIC_MBX_RVQ_ID		0

struct aic_rproc_mem_ranges {
	u32 bus_addr;
	u32 size;
};

struct aic_mbox {
	unsigned char name[16];
	struct mbox_chan *chan;
	struct mbox_client client;
	struct work_struct vq_work;
	int vq_id;
};

struct aic_rproc {
	struct aic_mbox mb;
	struct workqueue_struct *workqueue;
	struct rproc *rproc;
	void __iomem *rsc_va;
};

static char g_aic_rsc_table[RSC_TBL_SIZE] = "";

static int aic_rproc_mem_alloc(struct rproc *rproc,
			       struct rproc_mem_entry *mem)
{
	struct device *dev = rproc->dev.parent;
	void *va;

	dev_dbg(dev, "map memory: %pad+%zx\n", &mem->dma, mem->len);
	va = ioremap_wc(mem->dma, mem->len);
	if (IS_ERR_OR_NULL(va)) {
		dev_err(dev, "Unable to map memory region: %pad+0x%zx\n",
			&mem->dma, mem->len);
		return -ENOMEM;
	}

	/* Update memory entry va */
	mem->va = va;

	return 0;
}

static int aic_rproc_mem_release(struct rproc *rproc,
				 struct rproc_mem_entry *mem)
{
	dev_dbg(rproc->dev.parent, "unmap memory: %pa\n", &mem->dma);
	iounmap(mem->va);

	return 0;
}

static int aic_rproc_prepare(struct rproc *rproc)
{
	struct device *dev = rproc->dev.parent;
	struct device_node *np = dev->of_node;
	struct of_phandle_iterator it;
	struct rproc_mem_entry *mem;
	struct reserved_mem *rmem;
	int index = 0;

	struct resource_table *rsc_tb = (struct resource_table *)g_aic_rsc_table;
	struct fw_rsc_hdr *rsc_hdr = NULL;
	struct fw_rsc_vdev *rsc_vdev = NULL;
	struct fw_rsc_vdev_vring rsc_vdev_r[AIC_VRING_NUM] = {{0}};

	/* Register associated reserved memory regions */
	of_phandle_iterator_init(&it, np, "memory-region", NULL, 0);
	while (of_phandle_iterator_next(&it) == 0) {
		rmem = of_reserved_mem_lookup(it.node);
		if (!rmem) {
			of_node_put(it.node);
			dev_err(dev, "unable to get memory-region\n");
			return -EINVAL;
		}

		/*  No need to map vdev buffer */
		if (strncmp(it.node->name, "vdev0buffer",
			    strlen("vdev0buffer"))) {
			/* For VRing buffer, register memory region */
			mem = rproc_mem_entry_init(dev, NULL,
						   (dma_addr_t)rmem->base,
						   rmem->size, rmem->base,
						   aic_rproc_mem_alloc,
						   aic_rproc_mem_release,
						   it.node->name);
			rsc_vdev_r[index].da = rmem->base;
			rsc_vdev_r[index].pa = rmem->base;
			rsc_vdev_r[index].align = AIC_VRING_ALIGN;
			rsc_vdev_r[index].num = AIC_VRING_MSG_NUM;
			rsc_vdev_r[index].notifyid = index;
		} else {
			/* For share buffer, reserved memory */
			mem = rproc_of_resm_mem_entry_init(dev, index,
							   rmem->size,
							   rmem->base,
							   it.node->name);
		}

		if (!mem) {
			of_node_put(it.node);
			return -ENOMEM;
		}

		rproc_add_carveout(rproc, mem);
		index++;
	}

	/* Generate the resource table */

	rsc_tb->ver = 1;
	rsc_tb->num = 1;
	index = sizeof(struct resource_table) + sizeof(u32);
	rsc_tb->offset[0] = index;

	rsc_hdr = (struct fw_rsc_hdr *)&g_aic_rsc_table[index];
	rsc_hdr->type = RSC_VDEV;
	index += sizeof(struct fw_rsc_hdr);

	rsc_vdev = (struct fw_rsc_vdev *)&g_aic_rsc_table[index];
	rsc_vdev->id = VIRTIO_ID_RPMSG;
	rsc_vdev->notifyid = 0;
	rsc_vdev->status = 0;
	rsc_vdev->dfeatures = 1; // Enable VIRTIO_RPMSG_F_NS
	rsc_vdev->num_of_vrings = AIC_VRING_NUM;

	index += sizeof(struct fw_rsc_vdev);
	memcpy(&g_aic_rsc_table[index], rsc_vdev_r,
	       sizeof(struct fw_rsc_vdev_vring) * AIC_VRING_NUM);

	return 0;
}

static void aic_rproc_mb_vq_work(struct work_struct *work)
{
	struct aic_mbox *mb = container_of(work, struct aic_mbox, vq_work);
	struct rproc *rproc = dev_get_drvdata(mb->client.dev);

	mutex_lock(&rproc->lock);

	if (rproc->state != RPROC_RUNNING && rproc->state != RPROC_ATTACHED)
		goto unlock_mutex;

#ifndef CONFIG_ARTINCHIP_MBOX_ASYNC_MODE
	if (!mb->client.tx_block) {
		dev_info(&rproc->dev, "Set TX in block mode\n");
		mb->client.tx_block = true;
		mb->client.tx_tout = 5000; // ms
	}
#endif
	if (rproc_vq_interrupt(rproc, mb->vq_id) == IRQ_NONE)
		dev_warn(&rproc->dev, "no message found in vq%d\n", mb->vq_id);

unlock_mutex:
	mutex_unlock(&rproc->lock);
}

static void aic_rproc_mb_callback(struct mbox_client *cl, void *data)
{
	struct rproc *rproc = dev_get_drvdata(cl->dev);
	struct aic_mbox *mb = container_of(cl, struct aic_mbox, client);
	struct aic_rproc *ddata = rproc->priv;

	queue_work(ddata->workqueue, &mb->vq_work);
}

static void aic_rproc_free_mbox(struct rproc *rproc)
{
	struct aic_rproc *ddata = rproc->priv;

	if (ddata->mb.chan)
		mbox_free_channel(ddata->mb.chan);
	ddata->mb.chan = NULL;
}

static const struct aic_mbox aic_rproc_mbox = {
	.vq_id = AIC_MBX_RVQ_ID,
	.client = {
		.rx_callback = aic_rproc_mb_callback,
		.tx_block = false,
	},
};

static int aic_rproc_request_mbox(struct rproc *rproc)
{
	struct aic_rproc *ddata = rproc->priv;
	struct device *dev = &rproc->dev;
	struct mbox_client *cl;

	memcpy(&ddata->mb, &aic_rproc_mbox, sizeof(aic_rproc_mbox));

	cl = &ddata->mb.client;
	cl->dev = dev->parent;

	/* before irq */
	INIT_WORK(&ddata->mb.vq_work, aic_rproc_mb_vq_work);

	ddata->mb.chan = mbox_request_channel(cl, 0);
	if (IS_ERR(ddata->mb.chan)) {
		dev_warn(dev, "cannot get mbox\n");
		ddata->mb.chan = NULL;
		return -EPROBE_DEFER;
	}
	strncpy(ddata->mb.name, dev_name(ddata->mb.chan->mbox->dev), 16);
	return 0;
}

static int aic_rproc_start(struct rproc *rproc)
{
	return 0;
}

static int aic_rproc_stop(struct rproc *rproc)
{
	return 0;
}

static int aic_rproc_attach(struct rproc *rproc)
{
	return 0;
}

static int aic_rproc_detach(struct rproc *rproc)
{
	struct aic_rproc *ddata = rproc->priv;
	int err;

	/* Inform the remote processor of the detach */
	err = mbox_send_message(ddata->mb.chan, "stop");
	if (err < 0)
		dev_warn(&rproc->dev, "warning: remote FW detach without ack\n");
	return 0;
}

static void aic_rproc_kick(struct rproc *rproc, int vqid)
{
	struct aic_rproc *ddata = rproc->priv;
	int err, vectorid = vqid;

	if (WARN_ON(vqid >= AIC_VRING_NUM))
		return;

	if (!ddata->mb.chan)
		return;

	err = mbox_send_message(ddata->mb.chan, &vectorid);
	if (err < 0)
		dev_err(&rproc->dev, "%s: failed (%s, err:%d)\n",
			__func__, ddata->mb.name, err);
}

static struct resource_table *
aic_rproc_get_loaded_rsc_table(struct rproc *rproc, size_t *table_sz)
{
	struct aic_rproc *ddata = rproc->priv;

	/*
	 * Assuming the resource table fits in 1kB is fair.
	 * Notice for the detach, that this memory area has to be reserved
	 * in the coprocessor firmware for the resource table.
	 * On detach, the remoteproc core re-initializes this entire area
	 * by overwriting it with the initial values stored in rproc->clean_table.
	 */
	*table_sz = RSC_TBL_SIZE;
	return (struct resource_table *)ddata->rsc_va;
}

static const struct rproc_ops aic_rproc_ops = {
	.prepare	= aic_rproc_prepare,
	.start		= aic_rproc_start,
	.stop		= aic_rproc_stop,
	.attach		= aic_rproc_attach,
	.detach		= aic_rproc_detach,
	.kick		= aic_rproc_kick,
	.get_loaded_rsc_table = aic_rproc_get_loaded_rsc_table,
};

static const struct of_device_id aic_rproc_match[] = {
	{ .compatible = "artinchip,aic-rproc" },
	{},
};
MODULE_DEVICE_TABLE(of, aic_rproc_match);

static int aic_rproc_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct aic_rproc *ddata;
	struct device_node *np = dev->of_node;
	struct rproc *rproc;
	int ret;

	ret = dma_coerce_mask_and_coherent(dev, DMA_BIT_MASK(32));
	if (ret)
		return ret;

	rproc = rproc_alloc(dev, np->name, &aic_rproc_ops, NULL, sizeof(*ddata));
	if (!rproc)
		return -ENOMEM;

	ddata = rproc->priv;
	ddata->rproc = rproc;

	rproc->state = RPROC_DETACHED;
	rproc->has_iommu = false;

	ddata->workqueue = create_workqueue(dev_name(dev));
	if (!ddata->workqueue) {
		dev_err(dev, "cannot create workqueue\n");
		ret = -ENOMEM;
		goto free_resources;
	}

	platform_set_drvdata(pdev, rproc);

	ret = aic_rproc_request_mbox(rproc);
	if (ret)
		goto free_wkq;

	ddata->rsc_va = (struct resource_table *)g_aic_rsc_table;
	ret = rproc_add(rproc);
	if (ret)
		goto free_mb;

	return 0;

free_mb:
	aic_rproc_free_mbox(rproc);
free_wkq:
	destroy_workqueue(ddata->workqueue);
free_resources:
	rproc_resource_cleanup(rproc);
	if (device_may_wakeup(dev)) {
		dev_pm_clear_wake_irq(dev);
		device_init_wakeup(dev, false);
	}
	rproc_free(rproc);
	return ret;
}

static void aic_rproc_remove(struct platform_device *pdev)
{
	struct rproc *rproc = platform_get_drvdata(pdev);
	struct aic_rproc *ddata = rproc->priv;
	struct device *dev = &pdev->dev;

	if (atomic_read(&rproc->power) > 0)
		rproc_shutdown(rproc);

	rproc_del(rproc);
	aic_rproc_free_mbox(rproc);
	destroy_workqueue(ddata->workqueue);

	if (device_may_wakeup(dev)) {
		dev_pm_clear_wake_irq(dev);
		device_init_wakeup(dev, false);
	}
	rproc_free(rproc);
}

static int __maybe_unused aic_rproc_suspend(struct device *dev)
{
	return 0;
}

static int __maybe_unused aic_rproc_resume(struct device *dev)
{
	return 0;
}

static SIMPLE_DEV_PM_OPS(aic_rproc_pm_ops,
			 aic_rproc_suspend, aic_rproc_resume);

static struct platform_driver aic_rproc_driver = {
	.probe = aic_rproc_probe,
	.remove_new = aic_rproc_remove,
	.driver = {
		.name = AIC_RPROC_NAME,
		.pm = &aic_rproc_pm_ops,
		.of_match_table = of_match_ptr(aic_rproc_match),
	},
};
module_platform_driver(aic_rproc_driver);
