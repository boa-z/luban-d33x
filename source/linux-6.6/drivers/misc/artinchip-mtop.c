// SPDX-License-Identifier: GPL-2.0-only
/*
 * MTOP(Bandwidth Monitor) driver of Artinchip SoC
 *
 * Copyright (C) 2020-2025 Artinchip Technology Co., Ltd.
 * Authors:  Weijie Ding <weijie.ding@artinchip.com>
 */
#include <linux/err.h>
#include <linux/clk.h>
#include <linux/reset.h>
#include <linux/delay.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/io.h>
#include <linux/of_device.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/types.h>
#include <linux/pm_runtime.h>

#define MTOP_CTL			0x0000
#define MTOP_TIME_CNT			0x0004
#define MTOP_IRQ_CTL			0x0008
#define MTOP_IRQ_STA			0x000C
#define MTOP_AHB_WCNT			0x0700
#define MTOP_AHB_RCNT			0x0704
#define MTOP_PORT_WCNT(g, p)		(0x0100 + (g) * 0x100 + (p) * 0x20)
#define MTOP_PORT_RCNT(g, p)		(0x0104 + (g) * 0x100 + (p) * 0x20)

#define MTOP_TRIG			BIT(29)
#define MTOP_MODE			BIT(28)
#define MTOP_EN				BIT(0)
#define MTOP_VERSION			0x0FFC

#define MTOP_GROUP_MAX			7
#define MTOP_PORT_MAX			16
//axi0
#define POS_CPU				(0 * MTOP_PORT_MAX + 0)

#ifdef CONFIG_ARTINCHIP_MTOP_V30
//axi1
#define POS_USBD			(1 * MTOP_PORT_MAX + 0)
#define POS_GPAMC			(1 * MTOP_PORT_MAX + 1)
#define POS_SDMC0			(1 * MTOP_PORT_MAX + 2)
#define POS_SDMC1			(1 * MTOP_PORT_MAX + 3)
#define POS_QSPI			(1 * MTOP_PORT_MAX + 4)
#define POS_USBH0			(1 * MTOP_PORT_MAX + 5)
#define POS_USBH1			(1 * MTOP_PORT_MAX + 6)
//axi2
#define POS_DVP				(2 * MTOP_PORT_MAX + 0)
#define POS_DE				(2 * MTOP_PORT_MAX + 1)
#define POS_DMA0			(2 * MTOP_PORT_MAX + 2)
#define POS_DMA1			(2 * MTOP_PORT_MAX + 3)
#define POS_DMA2			(2 * MTOP_PORT_MAX + 4)
//axi3
#define POS_SCAN0			(3 * MTOP_PORT_MAX + 0)
#define POS_SCAN1			(3 * MTOP_PORT_MAX + 1)
#define POS_PRT				(3 * MTOP_PORT_MAX + 2)
//axi4
#define POS_JPEG0			(4 * MTOP_PORT_MAX + 0)
#define POS_JPEG1			(4 * MTOP_PORT_MAX + 1)
#define POS_ROT				(4 * MTOP_PORT_MAX + 2)
#define POS_HT				(4 * MTOP_PORT_MAX + 3)
#define POS_CRS0			(4 * MTOP_PORT_MAX + 4)
#define POS_CRS1			(4 * MTOP_PORT_MAX + 5)
#define POS_PP0				(4 * MTOP_PORT_MAX + 6)
#define POS_PP1				(4 * MTOP_PORT_MAX + 7)
#define POS_EHC				(4 * MTOP_PORT_MAX + 8)
#define POS_EHC1			(4 * MTOP_PORT_MAX + 9)
#define POS_US				(4 * MTOP_PORT_MAX + 10)
#define POS_JBIG0			(4 * MTOP_PORT_MAX + 11)
#define POS_JBIG1			(4 * MTOP_PORT_MAX + 12)
//ahb
#define POS_AHB				(6 * MTOP_PORT_MAX + 0)
#endif

#ifdef CONFIG_ARTINCHIP_MTOP_V40
//axi1
#define POS_DMA0			(1 * MTOP_PORT_MAX + 1)
#define POS_DMA1			(1 * MTOP_PORT_MAX + 2)
#define POS_CE				(1 * MTOP_PORT_MAX + 3)
#define POS_HARB0			(1 * MTOP_PORT_MAX + 4)
#define POS_HARB1			(1 * MTOP_PORT_MAX + 5)
//axi2
#define POS_R_CPU			(2 * MTOP_PORT_MAX + 0)
#define POS_R_DMA			(2 * MTOP_PORT_MAX + 1)
//axi3
#define	POS_VE				(3 * MTOP_PORT_MAX + 0)
//axi4
#define POS_DE				(4 * MTOP_PORT_MAX + 0)
#define POS_DVP				(4 * MTOP_PORT_MAX + 1)
#define POS_MIPI_CSI			(4 * MTOP_PORT_MAX + 2)
#define POS_MIPI_DSI_RX			(4 * MTOP_PORT_MAX + 3)
#define POS_LVDS_RX			(4 * MTOP_PORT_MAX + 4)
//axi5
#define POS_DIT				(5 * MTOP_PORT_MAX + 0)
#define POS_GE				(5 * MTOP_PORT_MAX + 1)
#endif

#define ATTR_SHOW(name, pos, ctl) \
	static ssize_t name##_show(struct device *dev,			\
			   struct device_attribute *attr, char *buf)	\
	{								\
		struct mtop_dev *mtop = dev_get_drvdata(dev);		\
		return sprintf(buf, "%d\n", mtop->port_bw[(pos)].ctl);	\
	}

#define MTOP_ATTR_SHOW(name, pos)	\
	ATTR_SHOW(name##_rd, pos, rcnt) \
	ATTR_SHOW(name##_wr, pos, wcnt) \
	DEVICE_ATTR_RO(name##_rd); 	\
	DEVICE_ATTR_RO(name##_wr);	\

struct port_bandwidth {
	u32 wcnt;
	u32 rcnt;
};

struct mtop_dev {
	u32 group_num;
	const u32 *port_num;
	void __iomem *base;

	struct clk *clk;
	struct reset_control *rst;
	struct attribute_group attrs;
	volatile struct port_bandwidth port_bw[MTOP_GROUP_MAX * MTOP_PORT_MAX];
};
#ifdef CONFIG_ARTINCHIP_MTOP_V30
static const u32 port_num_v30[] = {1, 7, 5, 3, 13, 0, 1};
#endif
#ifdef CONFIG_ARTINCHIP_MTOP_V40
static const u32 port_num_v40[] = {1, 6, 2, 1, 5, 2, 0};
#endif

static irqreturn_t aic_mtop_irq(int irqno, void *dev_id)
{
	u32 irq_sta;
	u32 g, p, pos;
	struct mtop_dev *mtop = dev_id;

	irq_sta = readl(mtop->base + MTOP_IRQ_STA);

	/* MTOP IRQ */
	if (irq_sta & MTOP_EN) {
		for (g = 0; g < mtop->group_num; g++)
			for (p = 0; p < mtop->port_num[g]; p++) {
				pos = g * MTOP_PORT_MAX + p;
				mtop->port_bw[pos].wcnt =
					readl(mtop->base + MTOP_PORT_WCNT(g, p));
				mtop->port_bw[pos].rcnt =
					readl(mtop->base + MTOP_PORT_RCNT(g, p));
			}
		writel(irq_sta, mtop->base + MTOP_IRQ_STA);
	}
	return IRQ_HANDLED;
}

static ssize_t enable_store(struct device *dev,
			    struct device_attribute *attr,
			    const char *buf, size_t size)
{
	unsigned int val;
	unsigned int reg_value;
	struct mtop_dev *mtop = dev_get_drvdata(dev);
	int res = kstrtouint(buf, 10, &val);

	if (res < 0)
		return res;

	if (val != 0 && val != 1)
		return -EINVAL;

	if (val == 1 && pm_runtime_status_suspended(dev))
		pm_runtime_get_sync(dev);

	reg_value = readl(mtop->base + MTOP_CTL);
	reg_value &= ~MTOP_EN;
	reg_value |= val;
	writel(reg_value, mtop->base + MTOP_CTL);

	if (val == 0 && !pm_runtime_status_suspended(dev))
		pm_runtime_put(dev);

	return size;
}

static ssize_t set_period_store(struct device *dev,
				struct device_attribute *attr,
				const char *buf, size_t size)
{
	struct mtop_dev *mtop = dev_get_drvdata(dev);
	unsigned int sec, freq;
	int res;

	res = kstrtouint(buf, 10, &sec);
	if (res < 0)
		return res;

	pm_runtime_get_sync(dev);
	freq = clk_get_rate(mtop->clk);
	/* Configure the period count, triggering interrupt every sec seconds */
	writel(sec * freq - 1, mtop->base + MTOP_TIME_CNT);
	pm_runtime_put(dev);

	return size;
}

static ssize_t version_show(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	struct mtop_dev *mtop = dev_get_drvdata(dev);

	void __iomem *base = mtop->base;
	int version = readl(base + MTOP_VERSION);

#ifdef CONFIG_ARTINCHIP_MTOP_V40
	version = 0x00000400;
#endif

	return sprintf(buf, "%d.%d\n", version >> 8, version & 0xff);
}

// axi0
MTOP_ATTR_SHOW(cpu,  POS_CPU)

#ifdef CONFIG_ARTINCHIP_MTOP_V30
// axi1
MTOP_ATTR_SHOW(usbd, POS_USBD)
MTOP_ATTR_SHOW(gmac, POS_GPAMC)
MTOP_ATTR_SHOW(sdmc0, POS_SDMC0)
MTOP_ATTR_SHOW(sdmc1, POS_SDMC1)
MTOP_ATTR_SHOW(qspi, POS_QSPI)
MTOP_ATTR_SHOW(usbh0, POS_USBH0)
MTOP_ATTR_SHOW(usbh1, POS_USBH1)
// axi2
MTOP_ATTR_SHOW(dvp,  POS_DVP)
MTOP_ATTR_SHOW(de,   POS_DE)
MTOP_ATTR_SHOW(dma0, POS_DMA0)
MTOP_ATTR_SHOW(dma1, POS_DMA1)
MTOP_ATTR_SHOW(dma2, POS_DMA2)
//axi3
MTOP_ATTR_SHOW(scan0, POS_SCAN0)
MTOP_ATTR_SHOW(scan1, POS_SCAN1)
MTOP_ATTR_SHOW(prt, POS_PRT)
//axi4
MTOP_ATTR_SHOW(jpeg0, POS_JPEG0)
MTOP_ATTR_SHOW(jpeg1, POS_JPEG1)
MTOP_ATTR_SHOW(rot, POS_ROT)
MTOP_ATTR_SHOW(ht, POS_HT)
MTOP_ATTR_SHOW(crs0, POS_CRS0)
MTOP_ATTR_SHOW(crs1, POS_CRS1)
MTOP_ATTR_SHOW(pp0, POS_PP0)
MTOP_ATTR_SHOW(pp1, POS_PP1)
MTOP_ATTR_SHOW(ehc0, POS_EHC)
MTOP_ATTR_SHOW(ehc1, POS_EHC1)
MTOP_ATTR_SHOW(us, POS_US)
MTOP_ATTR_SHOW(jbig0, POS_JBIG0)
MTOP_ATTR_SHOW(jbig1, POS_JBIG1)
//ahb
MTOP_ATTR_SHOW(ahb,  POS_AHB)
#endif

#ifdef CONFIG_ARTINCHIP_MTOP_V40
// axi1
MTOP_ATTR_SHOW(dma0, POS_DMA0)
MTOP_ATTR_SHOW(dma1, POS_DMA1)
MTOP_ATTR_SHOW(ce, POS_CE)
MTOP_ATTR_SHOW(harb0, POS_HARB0)
MTOP_ATTR_SHOW(harb1, POS_HARB1)
// axi2
MTOP_ATTR_SHOW(r_cpu,  POS_R_CPU)
MTOP_ATTR_SHOW(r_dma,  POS_R_DMA)
// axi3
MTOP_ATTR_SHOW(ve,  POS_VE)
// axi4
MTOP_ATTR_SHOW(de, POS_DE)
MTOP_ATTR_SHOW(dvp, POS_DVP)
MTOP_ATTR_SHOW(mipi_csi, POS_MIPI_CSI)
MTOP_ATTR_SHOW(mipi_dsi_rx, POS_MIPI_DSI_RX)
MTOP_ATTR_SHOW(lvds_rx, POS_LVDS_RX)
// axi5
MTOP_ATTR_SHOW(dit,  POS_DIT)
MTOP_ATTR_SHOW(ge,  POS_GE)
#endif

DEVICE_ATTR_RO(version);
DEVICE_ATTR_WO(enable);
DEVICE_ATTR_WO(set_period);

#ifdef CONFIG_ARTINCHIP_MTOP_V30
static struct attribute *mtop_attrs[] = {
	&dev_attr_version.attr,
	// axi0
	&dev_attr_cpu_wr.attr,
	&dev_attr_cpu_rd.attr,
	// axi1
	&dev_attr_usbd_wr.attr,
	&dev_attr_usbd_rd.attr,
	&dev_attr_gmac_wr.attr,
	&dev_attr_gmac_rd.attr,
	&dev_attr_sdmc0_wr.attr,
	&dev_attr_sdmc0_rd.attr,
	&dev_attr_sdmc1_wr.attr,
	&dev_attr_sdmc1_rd.attr,
	&dev_attr_qspi_wr.attr,
	&dev_attr_qspi_rd.attr,
	&dev_attr_usbh0_wr.attr,
	&dev_attr_usbh0_rd.attr,
	&dev_attr_usbh1_wr.attr,
	&dev_attr_usbh1_rd.attr,
	// axi2
	&dev_attr_dvp_wr.attr,
	&dev_attr_dvp_rd.attr,
	&dev_attr_de_wr.attr,
	&dev_attr_de_rd.attr,
	&dev_attr_dma0_wr.attr,
	&dev_attr_dma0_rd.attr,
	&dev_attr_dma1_wr.attr,
	&dev_attr_dma1_rd.attr,
	&dev_attr_dma2_wr.attr,
	&dev_attr_dma2_rd.attr,
	// axi3
	&dev_attr_scan0_wr.attr,
	&dev_attr_scan0_rd.attr,
	&dev_attr_scan1_wr.attr,
	&dev_attr_scan1_rd.attr,
	&dev_attr_prt_wr.attr,
	&dev_attr_prt_rd.attr,
	//axi4
	&dev_attr_jpeg0_wr.attr,
	&dev_attr_jpeg0_rd.attr,
	&dev_attr_jpeg1_wr.attr,
	&dev_attr_jpeg1_rd.attr,
	&dev_attr_rot_wr.attr,
	&dev_attr_rot_rd.attr,
	&dev_attr_ht_wr.attr,
	&dev_attr_ht_rd.attr,
	&dev_attr_crs0_wr.attr,
	&dev_attr_crs0_rd.attr,
	&dev_attr_crs1_wr.attr,
	&dev_attr_crs1_rd.attr,
	&dev_attr_pp0_wr.attr,
	&dev_attr_pp0_rd.attr,
	&dev_attr_pp1_wr.attr,
	&dev_attr_pp1_rd.attr,
	&dev_attr_ehc0_wr.attr,
	&dev_attr_ehc0_rd.attr,
	&dev_attr_ehc1_wr.attr,
	&dev_attr_ehc1_rd.attr,
	&dev_attr_us_wr.attr,
	&dev_attr_us_rd.attr,
	&dev_attr_jbig0_wr.attr,
	&dev_attr_jbig0_rd.attr,
	&dev_attr_jbig1_wr.attr,
	&dev_attr_jbig1_rd.attr,
	// ahb
	&dev_attr_ahb_wr.attr,
	&dev_attr_ahb_rd.attr,
	&dev_attr_enable.attr,
	&dev_attr_set_period.attr,
	NULL,
};
#endif

#ifdef CONFIG_ARTINCHIP_MTOP_V40
static struct attribute *mtop_attrs[] = {
	// axi0
	&dev_attr_cpu_wr.attr,
	&dev_attr_cpu_rd.attr,
	// axi1
	&dev_attr_dma0_wr.attr,
	&dev_attr_dma0_rd.attr,
	&dev_attr_dma1_wr.attr,
	&dev_attr_dma1_rd.attr,
	&dev_attr_ce_wr.attr,
	&dev_attr_ce_rd.attr,
	&dev_attr_harb0_wr.attr,
	&dev_attr_harb0_rd.attr,
	&dev_attr_harb1_wr.attr,
	&dev_attr_harb1_rd.attr,
	// axi2
	&dev_attr_r_cpu_wr.attr,
	&dev_attr_r_cpu_rd.attr,
	&dev_attr_r_dma_wr.attr,
	&dev_attr_r_dma_rd.attr,
	// axi3
	&dev_attr_ve_wr.attr,
	&dev_attr_ve_rd.attr,
	// axi4
	&dev_attr_de_wr.attr,
	&dev_attr_de_rd.attr,
	&dev_attr_dvp_wr.attr,
	&dev_attr_dvp_rd.attr,
	&dev_attr_mipi_csi_wr.attr,
	&dev_attr_mipi_csi_rd.attr,
	&dev_attr_mipi_dsi_rx_wr.attr,
	&dev_attr_mipi_dsi_rx_rd.attr,
	&dev_attr_lvds_rx_wr.attr,
	&dev_attr_lvds_rx_rd.attr,
	// axi5
	&dev_attr_dit_wr.attr,
	&dev_attr_dit_rd.attr,
	&dev_attr_ge_wr.attr,
	&dev_attr_ge_rd.attr,

	&dev_attr_version.attr,
	&dev_attr_enable.attr,
	&dev_attr_set_period.attr,
	NULL,
};
#endif

static struct attribute_group mtop_attr_group = {
	.name = "mtop",
	.attrs = mtop_attrs,
};

static const struct of_device_id aic_mtop_match[] = {
#ifdef CONFIG_ARTINCHIP_MTOP_V30
	{ .compatible = "artinchip,aic-mtop-v3.0", .data = &port_num_v30 },
#endif
#ifdef CONFIG_ARTINCHIP_MTOP_V40
	{ .compatible = "artinchip,aic-mtop-v4.0", .data = &port_num_v40 },
#endif
	{ /* sentinel */ }
};

static int aic_mtop_probe(struct platform_device *pdev)
{
	struct mtop_dev *mtop;
	const u32 *match;
	struct resource *res;
	int irq, ret;

	mtop = devm_kzalloc(&pdev->dev, sizeof(struct mtop_dev), GFP_KERNEL);
	if (!mtop)
		return -ENOMEM;

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	mtop->base = devm_ioremap_resource(&pdev->dev, res);
	if (IS_ERR(mtop->base))
		return PTR_ERR(mtop->base);

	/* Get version */
	match = of_device_get_match_data(&pdev->dev);

	mtop->port_num = match;
	mtop->group_num = MTOP_GROUP_MAX;

	mtop->clk = devm_clk_get(&pdev->dev, NULL);
	if (IS_ERR(mtop->clk)) {
		dev_err(&pdev->dev, "no clock defined\n");
		return PTR_ERR(mtop->clk);
	}

	/* Enable MTOP module clock */
	ret = clk_prepare_enable(mtop->clk);
	if (ret)
		return ret;

	mtop->rst = devm_reset_control_get_exclusive(&pdev->dev, NULL);
	if (IS_ERR(mtop->rst)) {
		ret = PTR_ERR(mtop->rst);
		goto disable_clk;
	}

	ret = reset_control_deassert(mtop->rst);
	if (ret)
		goto disable_clk;

	platform_set_drvdata(pdev, mtop);

	irq = platform_get_irq(pdev, 0);
	if (irq < 0) {
		dev_err(&pdev->dev, "Failed to get irq\n");
		goto disable_rst;
	}

	ret = devm_request_irq(&pdev->dev, irq, aic_mtop_irq, 0,
					dev_name(&pdev->dev), mtop);
	if (ret) {
		dev_err(&pdev->dev, "Failed to request irq\n");
		goto disable_rst;
	}

	/* Enable interrupt */
	writel(0x1, mtop->base + MTOP_IRQ_CTL);

	pm_runtime_enable(&pdev->dev);
	pm_runtime_set_active(&pdev->dev);

	ret = sysfs_create_group(&pdev->dev.kobj, &mtop_attr_group);
	if (ret)
		return ret;

	dev_info(&pdev->dev, "MTOP Module Initialized!\n");
	return 0;

disable_rst:
	reset_control_assert(mtop->rst);
disable_clk:
	clk_disable_unprepare(mtop->clk);

	return ret;
}

static int aic_mtop_remove(struct platform_device *pdev)
{
	struct mtop_dev *mtop = platform_get_drvdata(pdev);

	/* Disable interrupt */
	writel(0, mtop->base + MTOP_IRQ_CTL);

	/* Disable MTOP */
	writel(0, mtop->base + MTOP_CTL);

	sysfs_remove_group(&pdev->dev.kobj, &mtop_attr_group);
	pm_runtime_disable(&pdev->dev);

	return 0;
}

#ifdef CONFIG_PM
static int aic_mtop_runtime_suspend(struct device *dev)
{
	struct mtop_dev *mtop = dev_get_drvdata(dev);

	reset_control_assert(mtop->rst);
	clk_disable_unprepare(mtop->clk);
	return 0;
}

static int aic_mtop_runtime_resume(struct device *dev)
{
	struct mtop_dev *mtop = dev_get_drvdata(dev);

	clk_prepare_enable(mtop->clk);
	reset_control_deassert(mtop->rst);

	writel(0x1, mtop->base + MTOP_IRQ_CTL);
	return 0;
}

static const struct dev_pm_ops mtop_pm_ops = {
	SET_SYSTEM_SLEEP_PM_OPS(aic_mtop_runtime_suspend,
				aic_mtop_runtime_resume)
};

#define MTOP_DEV_PM_OPS	(&mtop_pm_ops)
#else
#define MTOP_DEV_PM_OPS	NULL
#endif

MODULE_DEVICE_TABLE(of, aic_mtop_match);

static struct platform_driver aic_mtop_driver = {
	.probe = aic_mtop_probe,
	.remove = aic_mtop_remove,
	.driver = {
		.name = "aic-mtop",
		.of_match_table = aic_mtop_match,
		.pm = MTOP_DEV_PM_OPS,
	},
};

module_platform_driver(aic_mtop_driver);

MODULE_DESCRIPTION("ArtInChip MTOP driver");
MODULE_AUTHOR("dwj <weijie.ding@artinchip.com>");
MODULE_LICENSE("GPL");
