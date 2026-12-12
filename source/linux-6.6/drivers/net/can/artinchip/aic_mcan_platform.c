// SPDX-License-Identifier: GPL-2.0-only
/*
 * IOMapped CAN bus driver for Bosch M_CAN controller in ArtInChip SoC
 *
 * Copyright (C) 2025-2026 ArtInChip Technology Co., Ltd.
 * Authors:  Deqiang Lin <deqiang.lin@artinchip.com>
 */

#include <linux/hrtimer.h>
#include <linux/phy/phy.h>
#include <linux/platform_device.h>
#include <linux/reset.h>
#include <linux/sysfs.h>
#include <linux/dmaengine.h>
#include <linux/dma-mapping.h>

#include "aic_mcan.h"
#include "aic_mcan_dmu.h"

static int aic_parse_filter(const char *str,
			    enum mcan_filter_type_t *type,
			    u32 *id, u32 *mask)
{
	const char *delimiter_pos;
	char delimiter;
	u32 val1, val2;
	size_t len;
	int ret;

	if (!str || !type || !id || !mask)
		return -EINVAL;

	len = strlen(str);
	if (len == 0)
		return -EINVAL;

	/* Find the delimiter */
	delimiter_pos = strpbrk(str, ",~&");
	if (!delimiter_pos)
		return -EINVAL;

	delimiter = *delimiter_pos;

	if (str[0] == delimiter)
		return -EINVAL;
	if (str[len - 2] == delimiter)	// skip \n
		return -EINVAL;

	/* Determine format type */
	switch (delimiter) {
	case '~':
		*type = FILTER_TYPE_RANGE;
		ret = sscanf(str, "%x~%x", &val1, &val2);
		break;
	case ',':
		*type = FILTER_TYPE_DUAL;
		ret = sscanf(str, "%x,%x", &val1, &val2);
		break;
	case '&':
		*type = FILTER_TYPE_MASK_CLASSIC;
		ret = sscanf(str, "%x&%x", &val1, &val2);
		break;
	default:
		return -EINVAL;
	}
	if (ret != 2)
		return ret;

	*id = val1;
	*mask = val2;

	return 0;
}

static u32 iomap_read_reg(struct aic_mcan_dev *cdev, int reg)
{
	struct aic_mcan_plat_priv *priv = cdev_to_priv(cdev);

	return readl(priv->base + reg);
}

static int iomap_read_mram(struct aic_mcan_dev *cdev, int offset, void *val, size_t val_count)
{
	struct aic_mcan_plat_priv *priv = cdev_to_priv(cdev);
	void __iomem *src = priv->mram_base + offset;

	while (val_count--) {
		*(unsigned int *)val = ioread32(src);
		val += 4;
		src += 4;
	}

	return 0;
}

static int iomap_write_reg(struct aic_mcan_dev *cdev, int reg, int val)
{
	struct aic_mcan_plat_priv *priv = cdev_to_priv(cdev);

	writel(val, priv->base + reg);

	return 0;
}

static int iomap_write_mram(struct aic_mcan_dev *cdev, int offset,
			    const void *val, size_t val_count)
{
	struct aic_mcan_plat_priv *priv = cdev_to_priv(cdev);
	void __iomem *dst = priv->mram_base + offset;

	while (val_count--) {
		iowrite32(*(unsigned int *)val, dst);
		val += 4;
		dst += 4;
	}

	return 0;
}

static struct aic_mcan_ops aic_mcan_plat_ops = {
	.read_reg = iomap_read_reg,
	.write_reg = iomap_write_reg,
	.write_mram = iomap_write_mram,
	.read_mram = iomap_read_mram,
};

static ssize_t enable_dmu_show(struct device *dev,
			       struct device_attribute *attr,
			       char *buf)
{
	struct platform_device *pdev = to_platform_device(dev);
	struct aic_mcan_dev *cdev = platform_get_drvdata(pdev);

	return sysfs_emit(buf, "%d\n", cdev->enable_dmu);
}

static ssize_t enable_dmu_store(struct device *dev,
				struct device_attribute *attr,
				const char *buf, size_t count)
{
	struct platform_device *pdev = to_platform_device(dev);
	struct aic_mcan_dev *cdev = platform_get_drvdata(pdev);
	int ret = 0;
	u16 value;

	if (cdev->opened)
		return -EBUSY;

	ret = kstrtou16(buf, 0, &value);
	if (ret)
		return ret;

	if (cdev->enable_dma && !value) {
		dev_warn(dev, "Cannot disable dmu when dma is enabled\n");
		return -EINVAL;
	}

	cdev->enable_dmu = !!value;
	return count;
}
static DEVICE_ATTR_RW(enable_dmu);

static ssize_t enable_tsu_show(struct device *dev,
			       struct device_attribute *attr,
			       char *buf)
{
	struct platform_device *pdev = to_platform_device(dev);
	struct aic_mcan_dev *cdev = platform_get_drvdata(pdev);

	return sysfs_emit(buf, "%d\n", cdev->enable_tsu);
}

static ssize_t enable_tsu_store(struct device *dev,
				struct device_attribute *attr,
				const char *buf, size_t count)
{
	struct platform_device *pdev = to_platform_device(dev);
	struct aic_mcan_dev *cdev = platform_get_drvdata(pdev);
	int ret = 0;
	u16 value;

	if (cdev->opened)
		return -EBUSY;

	ret = kstrtou16(buf, 0, &value);
	if (ret)
		return ret;

	cdev->enable_tsu = !!value;
	return count;
}
static DEVICE_ATTR_RW(enable_tsu);

static ssize_t accept_non_match_show(struct device *dev,
				     struct device_attribute *attr,
				     char *buf)
{
	struct platform_device *pdev = to_platform_device(dev);
	struct aic_mcan_dev *cdev = platform_get_drvdata(pdev);

	return sysfs_emit(buf, "%d\n", cdev->accept_non_match);
}

static ssize_t accept_non_match_store(struct device *dev,
				      struct device_attribute *attr,
				      const char *buf, size_t count)
{
	struct platform_device *pdev = to_platform_device(dev);
	struct aic_mcan_dev *cdev = platform_get_drvdata(pdev);
	int ret = 0;
	u16 value;

	if (cdev->opened)
		return -EBUSY;

	ret = kstrtou16(buf, 0, &value);
	if (ret)
		return ret;

	cdev->accept_non_match = !!value;
	return count;
}
static DEVICE_ATTR_RW(accept_non_match);
static ssize_t add_std_filter_store(struct device *dev,
				    struct device_attribute *attr,
				    const char *buf, size_t count)
{
	struct platform_device *pdev = to_platform_device(dev);
	struct aic_mcan_dev *cdev = platform_get_drvdata(pdev);
	enum mcan_filter_type_t type = 0;
	u32 id = 0, mask = 0;
	int ret = 0;

	if (cdev->opened)
		return -EBUSY;

	ret = aic_parse_filter(buf, &type, &id, &mask);
	if (ret)
		return ret;

	ret = aic_mcan_add_std_filter(cdev, type, id, mask);
	if (ret)
		return ret;
	return count;
}
static DEVICE_ATTR_WO(add_std_filter);

static ssize_t add_ext_filter_store(struct device *dev,
				    struct device_attribute *attr,
				    const char *buf, size_t count)
{
	struct platform_device *pdev = to_platform_device(dev);
	struct aic_mcan_dev *cdev = platform_get_drvdata(pdev);
	enum mcan_filter_type_t type = 0;
	u32 id = 0, mask = 0;
	int ret = 0;

	if (cdev->opened)
		return -EBUSY;

	ret = aic_parse_filter(buf, &type, &id, &mask);
	if (ret)
		return ret;

	ret = aic_mcan_add_ext_filter(cdev, type, id, mask);
	if (ret)
		return ret;
	return count;
}
static DEVICE_ATTR_WO(add_ext_filter);

static ssize_t clear_filter_store(struct device *dev,
				  struct device_attribute *attr,
				  const char *buf, size_t count)
{
	struct platform_device *pdev = to_platform_device(dev);
	struct aic_mcan_dev *cdev = platform_get_drvdata(pdev);
	int ret = 0;
	u16 value;

	if (cdev->opened)
		return -EBUSY;

	ret = kstrtou16(buf, 10, &value);
	if (ret)
		return ret;

	if (value != 1)
		return -EINVAL;

	ret = aic_mcan_clear_filter(cdev);
	if (ret)
		return ret;
	return count;
}
static DEVICE_ATTR_WO(clear_filter);

static ssize_t enable_dma_show(struct device *dev,
			       struct device_attribute *attr,
			       char *buf)
{
	struct platform_device *pdev = to_platform_device(dev);
	struct aic_mcan_dev *cdev = platform_get_drvdata(pdev);

	return sysfs_emit(buf, "%d\n", cdev->enable_dma);
}

static ssize_t enable_dma_store(struct device *dev,
				struct device_attribute *attr,
				const char *buf, size_t count)
{
	struct platform_device *pdev = to_platform_device(dev);
	struct aic_mcan_dev *cdev = platform_get_drvdata(pdev);
	int ret = 0;
	u16 value;

	if (cdev->opened)
		return -EBUSY;

	ret = kstrtou16(buf, 0, &value);
	if (ret)
		return ret;

	cdev->enable_dma = !!value;
	cdev->enable_dmu = cdev->enable_dma;
	return count;
}
static DEVICE_ATTR_RW(enable_dma);

static const struct attribute *aic_mcan_attr[] = {
	&dev_attr_enable_dmu.attr,
	&dev_attr_enable_tsu.attr,
	&dev_attr_accept_non_match.attr,
	&dev_attr_add_std_filter.attr,
	&dev_attr_add_ext_filter.attr,
	&dev_attr_clear_filter.attr,
	&dev_attr_enable_dma.attr,
	NULL
};

static int aic_plat_dma_request(struct aic_mcan_plat_priv *priv)
{
	struct aic_mcan_dev *cdev = &priv->cdev;
	struct dma_slave_config dma_config;
	struct device *dev = cdev->dev;
	int len = 0;
	int ret;

	// request resource for Tx Element
	cdev->chan_tx = dma_request_chan(dev, "tx");
	if (IS_ERR(cdev->chan_tx)) {
		ret = PTR_ERR(cdev->chan_tx);
		dev_err(dev, "Failed to request tx DMA channel (%d)\n", ret);
		return ret;
	}

	cdev->buf_tx = dma_alloc_coherent(dev, TXB_ELEMENT_SIZE,
					  &cdev->dma_buf_tx,
					  GFP_KERNEL);
	if (!cdev->buf_tx) {
		dev_err(dev, "Failed to alloc coherent buf for tx DMA channel\n");
		ret = -ENOMEM;
		goto free_tx_chan;
	}

	// request resource for Rx Element
	cdev->chan_rx = dma_request_chan(dev, "rx0");
	if (IS_ERR(cdev->chan_rx)) {
		ret = PTR_ERR(cdev->chan_rx);
		dev_err(dev, "Failed to request rx DMA channel (%d)\n", ret);
		goto free_tx_buf;
	}
	memset(&dma_config, 0, sizeof(dma_config));
	dma_config.src_addr = priv->reg_res->start + MCAN_DMU_RX0_ELEMENT;
	dma_config.src_addr_width = DMA_SLAVE_BUSWIDTH_4_BYTES;
	dma_config.src_maxburst = RXF0_ELEMENT_SIZE / 4;
	dma_config.direction = DMA_DEV_TO_MEM;

	ret = dmaengine_slave_config(cdev->chan_rx, &dma_config);
	if (ret < 0) {
		dev_err(dev, "Failed to configure rx DMA channel (%d)\n", ret);
		goto free_rx_chan;
	}

	// request resource for Tx Event Element
	cdev->chan_txe = dma_request_chan(dev, "txe");
	if (IS_ERR(cdev->chan_txe)) {
		ret = PTR_ERR(cdev->chan_txe);
		dev_err(dev, "Failed to request txe DMA channel (%d)\n", ret);
		goto free_rx_chan;
	}
	memset(&dma_config, 0, sizeof(dma_config));
	dma_config.src_addr = priv->reg_res->start + MCAN_DMU_TXE_ELEMENT;
	dma_config.src_addr_width = DMA_SLAVE_BUSWIDTH_4_BYTES;
	dma_config.src_maxburst = TXE_DMA_BLOCK_SIZE / 4;
	dma_config.direction = DMA_DEV_TO_MEM;

	ret = dmaengine_slave_config(cdev->chan_txe, &dma_config);
	if (ret < 0) {
		dev_err(dev, "Failed to configure txe DMA channel (%d)\n", ret);
		goto free_txe_chan;
	}

	len = cdev->watermark_rx * RXF0_ELEMENT_SIZE;
	len += cdev->watermark_txe * TXE_DMA_BLOCK_SIZE;
	cdev->buf_rx_txe = dma_alloc_coherent(dev, len,
					      &cdev->dma_buf_rx_txe,
					      GFP_KERNEL);
	if (!cdev->buf_rx_txe) {
		dev_err(dev, "Failed to alloc coherent buf for txe DMA channel\n");
		ret = -ENOMEM;
		goto free_txe_chan;
	}

	/* Allocate and init scatterlist for RX DMA (one entry per element) */
	cdev->sg_rx = kmalloc_array(cdev->watermark_rx,
				    sizeof(struct scatterlist), GFP_KERNEL);
	if (!cdev->sg_rx) {
		ret = -ENOMEM;
		goto free_rx_txe_buf;
	}

	/* Set up scatterlist: each entry = 72 bytes to consecutive memory offsets */
	sg_init_table(cdev->sg_rx, cdev->watermark_rx);
	{
		int i;

		for (i = 0; i < cdev->watermark_rx; i++) {
			sg_dma_address(&cdev->sg_rx[i]) =
				cdev->dma_buf_rx_txe + i * RXF0_ELEMENT_SIZE;
			sg_dma_len(&cdev->sg_rx[i]) = RXF0_ELEMENT_SIZE;
		}
		sg_mark_end(&cdev->sg_rx[cdev->watermark_rx - 1]);
	}

	return 0;

free_rx_txe_buf:
	dma_free_coherent(dev, len, cdev->buf_rx_txe,
			  cdev->dma_buf_rx_txe);
	cdev->buf_rx_txe = NULL;
free_txe_chan:
	dma_release_channel(cdev->chan_txe);
	cdev->chan_txe = NULL;
free_rx_chan:
	dma_release_channel(cdev->chan_rx);
	cdev->chan_rx = NULL;
free_tx_buf:
	dma_free_coherent(dev, TXB_ELEMENT_SIZE,
				cdev->buf_tx, cdev->dma_buf_tx);
	cdev->buf_tx = NULL;
free_tx_chan:
	dma_release_channel(cdev->chan_tx);
	cdev->chan_tx = NULL;

	return ret;
}

static void aic_plat_dma_release(struct aic_mcan_plat_priv *priv)
{
	struct aic_mcan_dev *cdev = &priv->cdev;
	int len = 0;

	len = cdev->watermark_rx * RXF0_ELEMENT_SIZE;
	len += cdev->watermark_txe * TXE_DMA_BLOCK_SIZE;

	kfree(cdev->sg_rx);
	cdev->sg_rx = NULL;

	dma_free_coherent(cdev->dev, len,
			  cdev->buf_rx_txe, cdev->dma_buf_rx_txe);
	cdev->buf_rx_txe = NULL;

	dma_release_channel(cdev->chan_txe);
	cdev->chan_txe = NULL;

	dma_release_channel(cdev->chan_rx);
	cdev->chan_rx = NULL;

	dma_free_coherent(cdev->dev, TXB_ELEMENT_SIZE,
			  cdev->buf_tx, cdev->dma_buf_tx);
	cdev->buf_tx = NULL;

	dma_release_channel(cdev->chan_tx);
	cdev->chan_tx = NULL;
}

static int aic_mcan_plat_probe(struct platform_device *pdev)
{
	struct aic_mcan_dev *mcan_class;
	struct aic_mcan_plat_priv *priv;
	struct resource *res;
	void __iomem *addr;
	void __iomem *mram_addr;
	int irq = 0, ret = 0;

	mcan_class = aic_mcan_allocate_dev(&pdev->dev,
					   sizeof(struct aic_mcan_plat_priv));
	if (!mcan_class)
		return -ENOMEM;

	priv = cdev_to_priv(mcan_class);

	ret = aic_mcan_get_clocks(mcan_class);
	if (ret)
		goto probe_fail;

	priv->rst = devm_reset_control_get_optional_shared(&pdev->dev, NULL);
	if (IS_ERR(priv->rst)) {
		ret = PTR_ERR(priv->rst);
		goto probe_fail;
	}

	priv->reg_res = platform_get_resource_byname(pdev, IORESOURCE_MEM, "m_can");
	if (!priv->reg_res) {
		ret = -ENODEV;
		dev_err(&pdev->dev, "Failed to get registers resource of MCAN, ret: %d\n", ret);
		goto probe_fail;
	}

	addr = devm_ioremap(&pdev->dev, priv->reg_res->start, resource_size(priv->reg_res));
	if (IS_ERR(addr)) {
		ret = PTR_ERR(addr);
		dev_err(&pdev->dev, "Failed to ioremap registers of MCAN, ret: %d\n", ret);
		goto probe_fail;
	}

	irq = platform_get_irq_byname(pdev, "int0");
	if (irq < 0) {
		ret = irq;
		dev_err(&pdev->dev, "Failed to get irq of MCAN, ret: %d\n", ret);
		goto probe_fail;
	}

	/* message ram could be shared */
	res = platform_get_resource_byname(pdev, IORESOURCE_MEM, "message_ram");
	if (!res) {
		ret = -ENODEV;
		dev_err(&pdev->dev, "Failed to get message ram resource of MCAN, ret: %d\n", ret);
		goto probe_fail;
	}

	mram_addr = devm_ioremap(&pdev->dev, res->start, resource_size(res));
	if (!mram_addr) {
		ret = -ENOMEM;
		dev_err(&pdev->dev, "Failed to ioremap registers of MCAN, ret: %d\n", ret);
		goto probe_fail;
	}

	ret = sysfs_create_files(&pdev->dev.kobj, aic_mcan_attr);
	if (ret) {
		dev_err(&pdev->dev, "Failed to create sysfs files, ret: %d\n", ret);
		goto probe_fail;
	}

	ret = aic_plat_dma_request(priv);
	if (ret)
		goto remove_sysfs;

	priv->base = addr;
	priv->mram_base = mram_addr;

	mcan_class->net->irq = irq;
	mcan_class->pm_clock_support = 1;
	mcan_class->can.clock.freq = clk_get_rate(mcan_class->cclk);
	mcan_class->dev = &pdev->dev;

	mcan_class->ops = &aic_mcan_plat_ops;

	platform_set_drvdata(pdev, mcan_class);

	pm_runtime_enable(mcan_class->dev);
	ret = aic_mcan_register(mcan_class);
	if (ret)
		goto out_runtime_disable;

	dev_info(&pdev->dev, "reg base: 0x%px, mram base: 0x%px\n",
		 priv->base, priv->mram_base);
	dev_info(&pdev->dev, "Artinchip M_CAN controller load.");
	return ret;

out_runtime_disable:
	pm_runtime_disable(mcan_class->dev);
	aic_plat_dma_release(priv);
remove_sysfs:
	sysfs_remove_files(&pdev->dev.kobj, aic_mcan_attr);
probe_fail:
	aic_mcan_free_dev(mcan_class->net);
	return ret;
}

static __maybe_unused int aic_mcan_plat_suspend(struct device *dev)
{
	return aic_mcan_suspend(dev);
}

static __maybe_unused int aic_mcan_plat_resume(struct device *dev)
{
	return aic_mcan_resume(dev);
}

static void aic_mcan_plat_remove(struct platform_device *pdev)
{
	struct aic_mcan_plat_priv *priv = platform_get_drvdata(pdev);
	struct aic_mcan_dev *mcan_class = &priv->cdev;

	aic_mcan_unregister(mcan_class);
	aic_plat_dma_release(priv);
	sysfs_remove_files(&pdev->dev.kobj, aic_mcan_attr);


	aic_mcan_free_dev(mcan_class->net);
}

static int __maybe_unused aic_mcan_runtime_suspend(struct device *dev)
{
	struct aic_mcan_plat_priv *priv = dev_get_drvdata(dev);
	struct aic_mcan_dev *mcan_class = &priv->cdev;

	reset_control_assert(priv->rst);
	clk_disable_unprepare(mcan_class->cclk);
	return 0;
}

static int __maybe_unused aic_mcan_runtime_resume(struct device *dev)
{
	struct aic_mcan_plat_priv *priv = dev_get_drvdata(dev);
	struct aic_mcan_dev *mcan_class = &priv->cdev;

	reset_control_deassert(priv->rst);
	return clk_prepare_enable(mcan_class->cclk);
}

static const struct dev_pm_ops aic_mcan_pmops = {
	SET_RUNTIME_PM_OPS(aic_mcan_runtime_suspend,
			   aic_mcan_runtime_resume, NULL)
	SET_SYSTEM_SLEEP_PM_OPS(aic_mcan_plat_suspend, aic_mcan_plat_resume)
};

static const struct of_device_id aic_mcan_of_table[] = {
	{ .compatible = "artinchip,aic-mcan-v3.3.1", .data = NULL },
	{ /* sentinel */ },
};
MODULE_DEVICE_TABLE(of, aic_mcan_of_table);

static struct platform_driver aic_mcan_plat_driver = {
	.driver = {
		.name = "aic-mcan",
		.of_match_table = aic_mcan_of_table,
		.pm     = &aic_mcan_pmops,
	},
	.probe = aic_mcan_plat_probe,
	.remove_new = aic_mcan_plat_remove,
};

module_platform_driver(aic_mcan_plat_driver);

MODULE_AUTHOR("Deqiang Lin <deqiang.lin@artinchip.com>");
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("M_CAN driver for IO Mapped Bosch controllers in ArtInChip SoC");
