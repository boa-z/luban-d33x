// SPDX-License-Identifier: GPL-2.0-only
/*
 * Thermal Sensor driver of ArtInChip SoC
 *
 * Copyright (C) 2020-2026 ArtInChip Technology Co., Ltd.
 */

#include <linux/clk.h>
#include <linux/completion.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/reset.h>
#include <linux/thermal.h>

#define AIC_TSEN_V2_NAME	"aic-tsen-v2"
#define AIC_TSEN_V2_MAX_CH	4
#define AIC_TSEN_V2_TIMEOUT	msecs_to_jiffies(10000)

enum aic_tsen_v2_mode {
	AIC_TSEN_V2_MODE_SINGLE = 0,
	AIC_TSEN_V2_MODE_PERIOD = 1
};

enum aic_tsen_v2_msel_mode {
	AIC_TSEN_V2_MSEL_MODE_NORMAL = 0,
	AIC_TSEN_V2_MSEL_MODE_DIFF = 1
};

enum aic_tsen_v2_inverted_mode {
	AIC_TSEN_V2_MSEL_MODE_UNCHANGED = 0,
	AIC_TSEN_V2_MSEL_MODE_INVERTED = 1
};

/* Register definition of Thermal Sensor Controller */
#define TSEN_MCR	0x000
#define TSEN_INTR	0x004
#define TSEN_ACQ	0x010
#define TSENn_CFG(n)	(0x100 + (((n) & 0x3) << 5))
#define TSENn_ITV(n)	(0x100 + (((n) & 0x3) << 5) + 0x4)
#define TSENn_FIL(n)	(0x100 + (((n) & 0x3) << 5) + 0x8)
#define TSENn_DATA(n)	(0x100 + (((n) & 0x3) << 5) + 0xC)
#define TSENn_INT(n)	(0x100 + (((n) & 0x3) << 5) + 0x10)
#define TSENn_HTAV(n)	(0x100 + (((n) & 0x3) << 5) + 0x14)
#define TSENn_LTAV(n)	(0x100 + (((n) & 0x3) << 5) + 0x18)

#define TSEN_MCR_CH0_EN			BIT(16)
#define TSEN_MCR_CH_EN(n)		(TSEN_MCR_CH0_EN << (n))
#define TSEN_MCR_ADC_SEL_FLAG		BIT(1)
#define TSEN_MCR_EN			BIT(0)

#define TSEN_INTR_CH_INT_FLAG(n)	(BIT(16) << (n))
#define TSEN_INTR_CH_INT_EN(n)		(BIT(0) << (n))

#define TSENn_CFG_DIFF_MODE_SELECT	BIT(31)
#define TSENn_CFG_INVERTED_SELECT	BIT(27)
#define TSENn_CFG_PERIOD_SAMPLE_EN	BIT(1)
#define TSENn_CFG_SINGLE_SAMPLE_EN	BIT(0)

#define TSENn_ITV_SHIFT			16

#define TSENn_FIL_8_POINTS		3

#define TSENn_INT_LTA_VALID_FLAG	BIT(26)
#define TSENn_INT_HTA_RM_FLAG		BIT(25)
#define TSENn_INT_HTA_VALID_FLAG	BIT(24)
#define TSENn_INT_DAT_OVW_FLAG		BIT(17)
#define TSENn_INT_DAT_RDY_FLAG		BIT(16)
#define TSENn_INT_LTA_RM_IE		BIT(11)
#define TSENn_INT_LTA_VALID_IE		BIT(10)
#define TSENn_INT_HTA_RM_IE		BIT(9)
#define TSENn_INT_HTA_VALID_IE		BIT(8)
#define TSENn_INT_DATA_RDY_IE		BIT(0)

#define TSENn_HLTA_EN			BIT(31)
#define TSENn_HLTA_RM_THD_SHIFT		16
#define TSENn_HLTA_RM_THD_MASK		GENMASK(27, 16)
#define TSENn_HLTA_THD_MASK		GENMASK(11, 0)

#define TSENn_LTA_RM_THD(t)		((t) + 3 * 1000)
#define TSENn_HTA_RM_THD(t)		((t) - 3 * 1000)
#define TSEN_ADC_MAX_VALUE		0xfff

#define THERMAL_CORE_TEMP_AMPN_SCALE	1000
#define TSEN_CALIB_ACCURACY_SCALE	10 /* 10000 / 1000 */

enum aic_tsen_v2_adc_bit_width {
	AIC_TSEN_V2_ADC_12BIT = 0,
	AIC_TSEN_V2_ADC_14BIT = 1
};

struct aic_tsen_v2_cal {
	int slope;	/* 10000 * actual slope */
	int offset;	/* 10000 * actual offset */
};

struct aic_tsen_v2_plat_data {
	const u32 num;
	const struct aic_tsen_v2_cal ch[AIC_TSEN_V2_MAX_CH];
};

struct aic_tsen_v2;

struct aic_tsen_v2_ch {
	bool available;
	enum aic_tsen_v2_mode mode;
	u32 latest_data;	/* 1000 * actual temperature value */
	u32 smp_period;
	enum aic_tsen_v2_msel_mode diff_mode;
	bool inverted;

	bool hta_enable;
	u32 hta_thd;		/* ADC value */
	u32 hta_rm_thd;
	bool lta_enable;
	u32 lta_thd;
	u32 lta_rm_thd;

	struct completion complete;
	struct thermal_zone_device *zone;
	struct aic_tsen_v2 *tsen;
	int id;
};

/* AIC Thermal Sensor Dev Structure */
struct aic_tsen_v2 {
	void __iomem *regs;
	struct device *dev;
	struct clk *clk;
	struct reset_control *rst;
	u32 pclk_rate;
	u32 ch_num;
	int bit_width;

	struct aic_tsen_v2_ch chan[AIC_TSEN_V2_MAX_CH];
	const struct aic_tsen_v2_plat_data *data;
};

static const struct of_device_id aic_tsen_v2_id_table[];

static DEFINE_SPINLOCK(user_lock);

/* Temperature = ADC data * slope + offset. */
static s32 aic_tsen_v2_data2temp(u32 chan, u16 data,
				 const struct aic_tsen_v2_cal *cal)
{
	int temp;

	if (data == TSEN_ADC_MAX_VALUE || data == 0)
		return 0;

	temp = cal->slope * data + cal->offset;
	if ((temp % TSEN_CALIB_ACCURACY_SCALE) < TSEN_CALIB_ACCURACY_SCALE / 2)
		temp = temp / TSEN_CALIB_ACCURACY_SCALE;
	else
		temp = temp / TSEN_CALIB_ACCURACY_SCALE + 1;
	pr_debug("%s() chan%d temp: %d -> %d.%03d\n", __func__, chan, data,
		 temp / THERMAL_CORE_TEMP_AMPN_SCALE,
		 temp % THERMAL_CORE_TEMP_AMPN_SCALE);
	return temp;
}

/* ADC data = (Temperature - offset) / slope */
static u16 aic_tsen_v2_temp2data(s32 temp,
				 const struct aic_tsen_v2_cal *cal)
{
	int data = temp * TSEN_CALIB_ACCURACY_SCALE - cal->offset;

	return (u16)(data / cal->slope);
}

static u32 aic_tsen_v2_sec2itv(struct aic_tsen_v2 *tsen, u32 sec)
{
	return (tsen->pclk_rate >> 16) * sec;
}

static void aic_tsen_v2_enable(void __iomem *regs, bool enable)
{
	u32 mcr;
	unsigned long flags;

	spin_lock_irqsave(&user_lock, flags);

	mcr = readl(regs + TSEN_MCR);
	if (enable)
		mcr |= TSEN_MCR_EN;
	else
		mcr &= ~TSEN_MCR_EN;
	writel(mcr, regs + TSEN_MCR);

	if (enable)
		writel(0x30199, regs + TSEN_ACQ);

	spin_unlock_irqrestore(&user_lock, flags);
}

static void aic_tsen_v2_ch_enable(void __iomem *regs, u32 ch, bool enable)
{
	u32 mcr;
	unsigned long flags;

	spin_lock_irqsave(&user_lock, flags);

	mcr = readl(regs + TSEN_MCR);
	if (enable)
		mcr |= TSEN_MCR_CH_EN(ch);
	else
		mcr &= ~TSEN_MCR_CH_EN(ch);
	writel(mcr, regs + TSEN_MCR);

	spin_unlock_irqrestore(&user_lock, flags);
}

static void aic_tsen_v2_int_enable(void __iomem *regs, u32 ch, bool enable,
				   u32 detail)
{
	u32 val;

	val = readl(regs + TSEN_INTR);
	if (enable) {
		val |= TSEN_INTR_CH_INT_EN(ch);
		writel(detail, regs + TSENn_INT(ch));
	} else {
		val &= ~TSEN_INTR_CH_INT_EN(ch);
		writel(0, regs + TSENn_INT(ch));
	}
	writel(val, regs + TSEN_INTR);
}

#if defined(CONFIG_ARTINCHIP_THS_V12)
static void aic_tsen_v2_adc_sel_enable(void __iomem *regs, bool enable)
{
	u32 val;
	unsigned long flags;

	spin_lock_irqsave(&user_lock, flags);
	val = readl(regs + TSEN_MCR);
	if (enable)
		val |= TSEN_MCR_ADC_SEL_FLAG;
	else
		val &= ~TSEN_MCR_ADC_SEL_FLAG;
	writel(val, regs + TSEN_MCR);
	spin_unlock_irqrestore(&user_lock, flags);
}
#endif

static void aic_tsen_v2_period_mode(struct aic_tsen_v2 *tsen, u32 ch)
{
	struct aic_tsen_v2_ch *chan = &tsen->chan[ch];
	void __iomem *regs = tsen->regs;
	u32 val, detail = TSENn_INT_DATA_RDY_IE;
	unsigned long flags;

	spin_lock_irqsave(&user_lock, flags);

	if (chan->hta_enable) {
		detail |= TSENn_INT_HTA_RM_IE | TSENn_INT_HTA_VALID_IE;
		val = TSENn_HLTA_EN
			| ((chan->hta_rm_thd << TSENn_HLTA_RM_THD_SHIFT)
			   & TSENn_HLTA_RM_THD_MASK)
			| (chan->hta_thd & TSENn_HLTA_THD_MASK);
		writel(val, regs + TSENn_HTAV(ch));
	}

	if (chan->lta_enable) {
		detail |= TSENn_INT_LTA_RM_IE | TSENn_INT_LTA_VALID_IE;
		val = TSENn_HLTA_EN
			| ((chan->lta_rm_thd << TSENn_HLTA_RM_THD_SHIFT)
			   & TSENn_HLTA_RM_THD_MASK)
			| (chan->lta_thd & TSENn_HLTA_THD_MASK);
		writel(val, regs + TSENn_LTAV(ch));
	}

	aic_tsen_v2_int_enable(regs, ch, true, detail);
	writel(TSENn_FIL_8_POINTS, regs + TSENn_FIL(ch));
	writel((chan->smp_period << TSENn_ITV_SHIFT) | 0xffff,
	       regs + TSENn_ITV(ch));
	writel(readl(regs + TSENn_CFG(ch)) | TSENn_CFG_PERIOD_SAMPLE_EN,
	       regs + TSENn_CFG(ch));

	spin_unlock_irqrestore(&user_lock, flags);
	aic_tsen_v2_ch_enable(regs, ch, true);
}

static void aic_tsen_v2_single_mode(void __iomem *regs, u32 ch)
{
	unsigned long flags;

	spin_lock_irqsave(&user_lock, flags);
	writel(TSENn_FIL_8_POINTS, regs + TSENn_FIL(ch));
	writel(TSENn_CFG_SINGLE_SAMPLE_EN | readl(regs + TSENn_CFG(ch)),
	       regs + TSENn_CFG(ch));
	aic_tsen_v2_int_enable(regs, ch, true, TSENn_INT_DATA_RDY_IE);
	spin_unlock_irqrestore(&user_lock, flags);
}

static void aic_tsen_v2_diff_mode(struct aic_tsen_v2 *tsen, u32 ch)
{
	struct aic_tsen_v2_ch *chan = &tsen->chan[ch];
	u32 val = readl(tsen->regs + TSENn_CFG(ch));

	if (chan->diff_mode == AIC_TSEN_V2_MSEL_MODE_DIFF)
		val |= TSENn_CFG_DIFF_MODE_SELECT;
	else
		val &= ~TSENn_CFG_DIFF_MODE_SELECT;

	if (chan->inverted == AIC_TSEN_V2_MSEL_MODE_INVERTED)
		val |= TSENn_CFG_INVERTED_SELECT;
	else
		val &= ~TSENn_CFG_INVERTED_SELECT;

	writel(val, tsen->regs + TSENn_CFG(ch));
}

static int aic_tsen_v2_get_temp(struct thermal_zone_device *zone, int *temp)
{
	struct aic_tsen_v2_ch *chan = thermal_zone_device_priv(zone);
	struct aic_tsen_v2 *tsen = chan->tsen;
	const struct aic_tsen_v2_cal *cal;
	unsigned long left;
	s32 val;

	if (unlikely(chan->id >= tsen->ch_num))
		return -ECHRNG;
	if (!chan->available)
		return -ENODATA;

	cal = &tsen->data->ch[chan->id];

	if (chan->mode == AIC_TSEN_V2_MODE_PERIOD) {
		val = aic_tsen_v2_data2temp(chan->id, chan->latest_data, cal);
		goto out;
	}

	reinit_completion(&chan->complete);
	aic_tsen_v2_single_mode(tsen->regs, chan->id);
	aic_tsen_v2_ch_enable(tsen->regs, chan->id, true);

	left = wait_for_completion_timeout(&chan->complete, AIC_TSEN_V2_TIMEOUT);
	aic_tsen_v2_ch_enable(tsen->regs, chan->id, false);
	if (!left)
		return -ETIMEDOUT;

	val = aic_tsen_v2_data2temp(chan->id, chan->latest_data, cal);

out:
	*temp = val;
	return 0;
}

static void aic_tsen_v2_critical(struct thermal_zone_device *zone)
{
	struct aic_tsen_v2_ch *chan = thermal_zone_device_priv(zone);

	dev_warn(chan->tsen->dev, "ch%d reached critical temperature\n",
		 chan->id);
}

static const struct thermal_zone_device_ops aic_tsen_v2_zone_ops = {
	.get_temp = aic_tsen_v2_get_temp,
	.critical = aic_tsen_v2_critical,
};

static irqreturn_t aic_tsen_v2_irq_handle(int irq, void *dev_id)
{
	struct aic_tsen_v2 *tsen = dev_id;
	void __iomem *regs = tsen->regs;
	struct aic_tsen_v2_ch *chan;
	bool wake_thread = false;
	u32 status, detail;
	int i;

	spin_lock(&user_lock);

	status = readl(regs + TSEN_INTR);
	for (i = 0; i < tsen->ch_num; i++) {
		if (!(status & TSEN_INTR_CH_INT_FLAG(i)))
			continue;

		chan = &tsen->chan[i];
		detail = readl(regs + TSENn_INT(i));

		if (detail & TSENn_INT_DAT_RDY_FLAG) {
			chan->latest_data = readl(regs + TSENn_DATA(i));
			complete(&chan->complete);
		}
		writel(detail, regs + TSENn_INT(i));

		if (detail & TSENn_INT_DAT_OVW_FLAG)
			dev_warn(tsen->dev, "ch%d: data overwrite\n", i);
		if (detail & TSENn_INT_LTA_VALID_FLAG)
			dev_dbg(tsen->dev, "ch%d: low temperature alarm\n", i);
		if (detail & TSENn_INT_HTA_VALID_FLAG)
			wake_thread = true;
		if (detail & TSENn_INT_HTA_RM_FLAG)
			dev_dbg(tsen->dev, "ch%d: high temperature alarm removed\n",
				i);
	}

	spin_unlock(&user_lock);

	return wake_thread ? IRQ_WAKE_THREAD : IRQ_HANDLED;
}

static irqreturn_t aic_tsen_v2_irq_thread(int irq, void *dev_id)
{
	struct aic_tsen_v2 *tsen = dev_id;
	int i;

	for (i = 0; i < tsen->ch_num; i++) {
		if (tsen->chan[i].zone)
			thermal_zone_device_update(tsen->chan[i].zone,
						   THERMAL_EVENT_UNSPECIFIED);
	}

	return IRQ_HANDLED;
}

static int aic_tsen_v2_parse_dt(struct aic_tsen_v2 *tsen)
{
	struct device *dev = tsen->dev;
	struct device_node *child;
	struct aic_tsen_v2_ch *chan;
	u32 i = 0, val, hta;
	int ret;

	tsen->bit_width = AIC_TSEN_V2_ADC_12BIT;
#if defined(CONFIG_ARTINCHIP_THS_V12)
	if (of_property_read_bool(dev->of_node, "aic,adc-14bit"))
		tsen->bit_width = AIC_TSEN_V2_ADC_14BIT;
#endif

	for_each_child_of_node(dev->of_node, child) {
		if (i >= tsen->ch_num)
			break;

		chan = &tsen->chan[i];
		chan->available = of_device_is_available(child);
		if (!chan->available) {
			i++;
			continue;
		}

		chan->diff_mode = AIC_TSEN_V2_MSEL_MODE_NORMAL;
		if (of_property_read_bool(child, "aic,diff-mode"))
			chan->diff_mode = AIC_TSEN_V2_MSEL_MODE_DIFF;

		chan->inverted = AIC_TSEN_V2_MSEL_MODE_UNCHANGED;
		if (of_property_read_bool(child, "aic,inverted"))
			chan->inverted = AIC_TSEN_V2_MSEL_MODE_INVERTED;

		ret = of_property_read_u32(child, "aic,sample-period", &val);
		if (ret || !val) {
			chan->mode = AIC_TSEN_V2_MODE_SINGLE;
			i++;
			continue;
		}

		chan->mode = AIC_TSEN_V2_MODE_PERIOD;
		chan->smp_period = aic_tsen_v2_sec2itv(tsen, val);

		hta = 0;
		ret = of_property_read_u32(child, "aic,high-temp-thd", &hta);
		if (!ret && hta) {
			chan->hta_enable = true;
			chan->hta_thd = aic_tsen_v2_temp2data(
					hta, &tsen->data->ch[i]);
			chan->hta_rm_thd = aic_tsen_v2_temp2data(
					TSENn_HTA_RM_THD(hta), &tsen->data->ch[i]);
		}

		ret = of_property_read_u32(child, "aic,low-temp-thd", &val);
		if (!ret && val && val < hta) {
			chan->lta_enable = true;
			chan->lta_thd = aic_tsen_v2_temp2data(
					val, &tsen->data->ch[i]);
			chan->lta_rm_thd = aic_tsen_v2_temp2data(
					TSENn_LTA_RM_THD(val), &tsen->data->ch[i]);
		}

		i++;
	}

	return 0;
}

static int aic_tsen_v2_probe(struct platform_device *pdev)
{
	struct thermal_zone_device *zone;
	struct aic_tsen_v2 *tsen;
	struct clk *clk;
	const struct of_device_id *of_id;
	int ret, i;

	tsen = devm_kzalloc(&pdev->dev, sizeof(*tsen), GFP_KERNEL);
	if (!tsen)
		return -ENOMEM;

	of_id = of_match_node(aic_tsen_v2_id_table, pdev->dev.of_node);
	if (!of_id)
		return -EINVAL;
	tsen->data = of_id->data;
	tsen->dev = &pdev->dev;

	tsen->regs = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(tsen->regs))
		return PTR_ERR(tsen->regs);

	clk = devm_clk_get(&pdev->dev, "pclk");
	if (IS_ERR(clk)) {
		dev_err(&pdev->dev, "Failed to get pclk\n");
		return PTR_ERR(clk);
	}
	tsen->pclk_rate = clk_get_rate(clk);

	tsen->clk = devm_clk_get(&pdev->dev, "tsen");
	if (IS_ERR(tsen->clk)) {
		dev_err(&pdev->dev, "Failed to get tsen clock\n");
		return PTR_ERR(tsen->clk);
	}
	ret = clk_prepare_enable(tsen->clk);
	if (ret) {
		dev_err(&pdev->dev, "Failed to enable tsen clock\n");
		return ret;
	}

	tsen->rst = devm_reset_control_get_optional_shared(&pdev->dev, NULL);
	if (IS_ERR(tsen->rst)) {
		ret = PTR_ERR(tsen->rst);
		goto err_clk;
	}
	reset_control_deassert(tsen->rst);

	ret = platform_get_irq(pdev, 0);
	if (ret < 0)
		goto err_reset;

	ret = devm_request_threaded_irq(&pdev->dev, ret,
					aic_tsen_v2_irq_handle,
					aic_tsen_v2_irq_thread,
					IRQF_ONESHOT, AIC_TSEN_V2_NAME, tsen);
	if (ret) {
		dev_err(&pdev->dev, "Failed to request IRQ\n");
		goto err_reset;
	}

	tsen->ch_num = min_t(u32, tsen->data->num, AIC_TSEN_V2_MAX_CH);
	ret = aic_tsen_v2_parse_dt(tsen);
	if (ret)
		goto err_reset;

#if defined(CONFIG_ARTINCHIP_THS_V12)
	if (tsen->bit_width == AIC_TSEN_V2_ADC_12BIT)
		aic_tsen_v2_adc_sel_enable(tsen->regs, true);
#endif

	aic_tsen_v2_enable(tsen->regs, true);

	for (i = 0; i < tsen->ch_num; i++) {
		struct aic_tsen_v2_ch *chan = &tsen->chan[i];

		if (!chan->available)
			continue;

		chan->tsen = tsen;
		chan->id = i;
		init_completion(&chan->complete);

		if (chan->mode == AIC_TSEN_V2_MODE_PERIOD)
			aic_tsen_v2_period_mode(tsen, i);
		aic_tsen_v2_diff_mode(tsen, i);

		zone = devm_thermal_of_zone_register(&pdev->dev, i, chan,
						     &aic_tsen_v2_zone_ops);
		if (IS_ERR(zone)) {
			ret = PTR_ERR(zone);
			if (ret == -ENODEV) {
				dev_dbg(&pdev->dev,
					"ch%d has no thermal zone\n", i);
				ret = 0;
				continue;
			}
			dev_err(&pdev->dev,
				"Failed to register thermal zone for ch%d\n", i);
			goto err_hw;
		}
		chan->zone = zone;
	}

	platform_set_drvdata(pdev, tsen);
	dev_info(&pdev->dev, "Artinchip Thermal Sensor v2 Loaded.\n");

	return 0;

err_hw:
	aic_tsen_v2_enable(tsen->regs, false);
err_reset:
	reset_control_assert(tsen->rst);
err_clk:
	clk_disable_unprepare(tsen->clk);

	return ret;
}

static void aic_tsen_v2_remove(struct platform_device *pdev)
{
	struct aic_tsen_v2 *tsen = platform_get_drvdata(pdev);
	int i;

	for (i = 0; i < tsen->ch_num; i++) {
		if (tsen->chan[i].zone)
			thermal_zone_device_disable(tsen->chan[i].zone);
		aic_tsen_v2_ch_enable(tsen->regs, i, false);
	}

	aic_tsen_v2_enable(tsen->regs, false);
	reset_control_assert(tsen->rst);
	clk_disable_unprepare(tsen->clk);
}

#ifdef CONFIG_ARTINCHIP_THS_V11
static const struct aic_tsen_v2_plat_data aic_tsen_v2_data_v11 = {4, {
	{1264, -3006413}, {1264, -2999141},
	{1264, -3034872}, {1264, -3039615}}
};
#endif
#ifdef CONFIG_ARTINCHIP_THS_V12
static const struct aic_tsen_v2_plat_data aic_tsen_v2_data_v12 = {4, {
	{890, -1510900}, {890, -1513860},
	{890, -1518870}, {890, -1490740}}
};
#endif
#ifdef CONFIG_ARTINCHIP_THS_V121
static const struct aic_tsen_v2_plat_data aic_tsen_v2_data_v121 = {2, {
	{890, -1510900}, {890, -1513860}}
};
#endif

static const struct of_device_id aic_tsen_v2_id_table[] = {
#ifdef CONFIG_ARTINCHIP_THS_V11
	{
		.compatible = "artinchip,aic-tsen-v1.1",
		.data = &aic_tsen_v2_data_v11,
	},
#endif
#ifdef CONFIG_ARTINCHIP_THS_V12
	{
		.compatible = "artinchip,aic-tsen-v1.2",
		.data = &aic_tsen_v2_data_v12,
	},
#endif
#ifdef CONFIG_ARTINCHIP_THS_V121
	{
		.compatible = "artinchip,aic-tsen-v1.21",
		.data = &aic_tsen_v2_data_v121,
	},
#endif
	{}
};
MODULE_DEVICE_TABLE(of, aic_tsen_v2_id_table);

static struct platform_driver aic_tsen_v2_driver = {
	.probe = aic_tsen_v2_probe,
	.remove_new = aic_tsen_v2_remove,
	.driver = {
		.name = AIC_TSEN_V2_NAME,
		.of_match_table = aic_tsen_v2_id_table,
	},
};
module_platform_driver(aic_tsen_v2_driver);

MODULE_DESCRIPTION("Thermal Sensor v2 driver of ArtInChip SoC");
MODULE_LICENSE("GPL");
