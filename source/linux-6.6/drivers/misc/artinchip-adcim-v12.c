// SPDX-License-Identifier: GPL-2.0-only
/*
 * ADCIM driver of ArtInChip SoC
 *
 * Copyright (C) 2020-2025 ArtInChip Technology Co., Ltd.
 * Authors:  Siyao Li <siyao.li@artinchip.com>
 */
#include <linux/platform_device.h>
#include <linux/clk.h>
#include <linux/err.h>
#include <linux/io.h>
#include <linux/spinlock.h>
#include <linux/module.h>
#include <linux/reset.h>
#include <linux/of.h>
#include <linux/delay.h>
#include <linux/printk.h>

/* Register of ADCIM */
// 14 ADC address offset:0x0, 12 ADC address offset:0x800
#define ADCIM_MCSR				0x000
#define ADCIM_CALCSR				0x004
#define ADCIM_FIFOSTS				0x008

#define ADCIM_CAPDATA				0x00C
#define ADCIM_REFCALDATA			0x010
#define ADCIM_PREAMP				0x014
#define ADCIM_CAPCALCSR				0x018
#define ADCIM_CAP_DCALC10			0x020
#define ADCIM_CAP_DCALC32			0x024
#define ADCIM_CAP_DCALC54			0x028
#define ADCIM_CAP_DCALC76			0x02c
#define ADCIM_CAP_DCALC98			0x030
#define ADCIM_CAP_DCALC1110			0x034
#define ADCIM_CAP_DCALC1312			0x038
#define ADCIM_CAP_DCALC1514			0x03c
#define ADCIM_CAP_DCALC1716			0x040
#define ADCIM_CAP_DCALCX18			0x044
#define ADCIM_CAP_DMISC10			0x048
#define ADCIM_CAP_DMISC32			0x04c
#define ADCIM_CAP_DMISC54			0x050
#define ADCIM_CAP_DMISC76			0x054
#define ADCIM_CAP_DMISC98			0x058
#define ADCIM_CAP_DMISC1110			0x05c
#define ADCIM_CAP_DMISC1312			0x060
#define ADCIM_CAP_DMISC1514			0x064
#define ADCIM_CAP_DMISC1716			0x068

#define ADCIM_MCSR_SEMFLAG_MASK			GENMASK(10, 8)
#define ADCIM_MCSR_SEMFLAG_SHIFT		8
#define ADCIM_MCSR_MOD_EN			BIT(6)
#define ADCIM_MCSR_BUSY				BIT(5)
#define ADCIM_MCSR_CHN_MASK			GENMASK(4, 0)

#define ADCIM_CALCSR_CALVAL_UPD			BIT(31)
#define ADCIM_CALCSR_CALVAL_MASK		GENMASK(29, 16)
#define ADCIM_CALCSR_CALVAL_SHIFT		16
#define ADCIM_CALCSR_ADC_ACQ_MASK		GENMASK(15, 8)
#define ADCIM_CALCSR_ADC_ACQ_SHIFT		8
#define ADCIM_CALCSR_DCAL			BIT(1)
#define ADCIM_CALCSR_CAL_EN			BIT(0)
#define ADCIM_CALCSR_NUM			6

#define ADCIM_FIFOSTS_ADC_ARBITER_IDLE		BIT(6)
#define ADCIM_FIFOSTS_FIFO_ERR			BIT(5)
#define ADCIM_FIFOSTS_CTR_MASK			GENMASK(4, 0)

#define ADCIM_CAL_ADC_VAL_OFFSET		0x32
#define ADCIM_CAL_ADC_STANDARD_VAL		0x2000

#define ADCIM_VERSION				0xffc
#define ADCIM_ADC_TYPE_NUM			2 // 0:12 bit ADC, 1:14 bit ADC

#define AIC_ADCIM_DEFAULT_CLOCK			48000000

#ifdef CONFIG_ARTINCHIP_ADCIM_DM
#define ADCDM_SRAM_BASE				0x0400
#define ADCDM_RTP_CFG				(ADCDM_SRAM_BASE + 0x0000)
#define ADCDM_RTP_STS				(ADCDM_SRAM_BASE + 0x0004)
#define ADCDM_SRAM_CTL				(ADCDM_SRAM_BASE + 0x0008)
#define ADCDM_SRAM_DATA				(ADCDM_SRAM_BASE + 0x0010)
#define ADCDM_SRAM_ADDR				(ADCDM_SRAM_BASE + 0x0020)
#define ADCDM_VREF				(ADCDM_SRAM_BASE + 0x0030)
#define ADCDM_CAPOFFSET				(ADCDM_SRAM_BASE + 0x0040)
#define ADCDM_CAPD10				(ADCDM_SRAM_BASE + 0x0050)
#define ADCDM_CAPD32				(ADCDM_SRAM_BASE + 0x0054)
#define ADCDM_CAPD54				(ADCDM_SRAM_BASE + 0x0058)
#define ADCDM_CAPD76				(ADCDM_SRAM_BASE + 0x005C)
#define ADCDM_CAPD98				(ADCDM_SRAM_BASE + 0x0060)
#define ADCDM_CAPD1110				(ADCDM_SRAM_BASE + 0x0064)
#define ADCDM_CAPD1312				(ADCDM_SRAM_BASE + 0x0068)
#define ADCDM_CAPD1514				(ADCDM_SRAM_BASE + 0x006C)
#define ADCDM_CAPD1716				(ADCDM_SRAM_BASE + 0x0070)

#define ADCDM_RTP_CAL_VAL_SHIFT			16
#define ADCDM_RTP_CAL_VAL_MASK			GENMASK(27, 16)
#define ADCDM_RTP_PDET				BIT(0)

#define ADCDM_RTP_DRV_SHIFT			4
#define ADCDM_RTP_DRV_MASK			GENMASK(7, 4)
#define ADCDM_RTP_VPSEL_SHIFT			2
#define ADCDM_RTP_VPSEL_MASK			GENMASK(3, 2)
#define ADCDM_RTP_VNSEL_MASK			GENMASK(1, 0)

#define ADCDM_SRAM_CLR_MASK			BIT(31)
#define ADCDM_SRAM_MODE_SHIFT			8
#define ADCDM_SRAM_MODE				BIT(8)
#define ADCDM_SRAM_SEL_MASK			GENMASK(4, 0)
#define ADCDM_SRAM_SEL(n)			(n)
#define ADCDM_SRAM				ADCDM_SRAM_DATA
#define ADCDM_SRAM_SIZE				(128 * 4)

enum adcdm_sram_mode {
	ADCDM_NORMAL_MODE,
	ADCDM_DEBUG_MODE
};
#endif

enum aic_adc_bit_width {
	AIC_ADCIM_ADC_12BIT_ID = 0,
	AIC_ADCIM_ADC_14BIT_ID = 1
};

struct adcim_dev {
	int id;
	struct attribute_group attrs;
	void __iomem *regs;
	bool adc_14bit;
	u32 chan_num;
#ifdef CONFIG_ARTINCHIP_ADCIM_DM
	u32 dm_cur_chan;
#endif
	struct platform_device *pdev;
	struct clk *clk;
	unsigned int rate;
	struct reset_control *rst;
	int usr_cnt;
};

static struct adcim_dev g_adcim_dev[2];
static int g_adcim_caled_param;

static DEFINE_MUTEX(user_lock);

static void adcim_reg_enable(void __iomem *base, int offset, int bit)
{
	int tmp = readl(base + offset);

	tmp |= bit;
	writel(tmp, base + offset);
}

static void adcim_enable(void __iomem *regs)
{
	mutex_lock(&user_lock);
	adcim_reg_enable(regs, ADCIM_MCSR, ADCIM_MCSR_MOD_EN);
	writel(0x0fff3100, regs + ADCIM_PREAMP);
	mutex_unlock(&user_lock);
}

void adcim_request(void)
{
	mutex_lock(&user_lock);
	for (int i = 0; i < ADCIM_ADC_TYPE_NUM; i++)
		g_adcim_dev[i].usr_cnt++;
	mutex_unlock(&user_lock);
}
EXPORT_SYMBOL(adcim_request);

void adcim_release(void)
{
	mutex_lock(&user_lock);
	for (int i = 0; i < ADCIM_ADC_TYPE_NUM; i++)
		g_adcim_dev[i].usr_cnt--;
	mutex_unlock(&user_lock);
}
EXPORT_SYMBOL(adcim_release);

int adcim_set_calibration(struct device *dev, unsigned int val)
{
	int cal;
	struct adcim_dev *adcim = dev_get_drvdata(dev);

	if (val > 4095) {
		pr_err("The calibration value %d is too big\n", val);
		return -EINVAL;
	}

	mutex_lock(&user_lock);
	cal = readl(adcim->regs + ADCIM_CALCSR);
	cal = (cal & ~ADCIM_CALCSR_CALVAL_MASK)
		| (val << ADCIM_CALCSR_CALVAL_SHIFT);
	cal = cal | ADCIM_CALCSR_CALVAL_UPD;
	writel(cal, adcim->regs + ADCIM_CALCSR);
	mutex_unlock(&user_lock);

	return 0;
}
EXPORT_SYMBOL(adcim_set_calibration);

static int adcim_set_dcalmask(struct adcim_dev *adcim)
{
	int val;

	val = readl(adcim->regs + ADCIM_CALCSR);
	val = val | ADCIM_CALCSR_DCAL | ADCIM_CALCSR_ADC_ACQ_MASK;
	writel(val, adcim->regs + ADCIM_CALCSR);

	return val;
}

static ssize_t status_show(struct device *dev, struct device_attribute *devattr, char *buf)
{
	int mcsr;
	int fifo;
	int version;
	struct adcim_dev *adcim = dev_get_drvdata(dev);
	void __iomem *regs = adcim->regs;
#ifdef CONFIG_ARTINCHIP_ADCIM_DM
	int rtp_cfg, rtp_sts, sram_ctl;
#endif

	mutex_lock(&user_lock);
	mcsr = readl(regs + ADCIM_MCSR);
	fifo = readl(regs + ADCIM_FIFOSTS);
	version = readl(g_adcim_dev[AIC_ADCIM_ADC_14BIT_ID].regs + ADCIM_VERSION);

#ifdef CONFIG_ARTINCHIP_ADCIM_DM
	rtp_cfg = readl(regs + ADCDM_RTP_CFG);
	rtp_sts = readl(regs + ADCDM_RTP_STS);
	sram_ctl = readl(regs + ADCDM_SRAM_CTL);
#endif
	mutex_unlock(&user_lock);

	return sprintf(buf, "In ADCIM V%d.%02d:\n"
		       "Busy state: %d\n"
		       "Semflag: %ld\n"
		       "Current Channel: %ld\n"
		       "ADC Arbiter Idle: %d\n"
		       "FIFO Error: %d\n"
		       "FIFO Counter: %ld\n"
#ifdef CONFIG_ARTINCHIP_ADCIM_DM
		       "\nIn DM:\nMode: %s, Current channel: %d/%ld\n"
		       "Calibration val: %ld\n"
		       "RTP PDET: %ld, DRV: %ld, VPSEL: %ld, VNSEL: %ld\n"
#endif
		       , version >> 8, version & 0xff,
		       (mcsr & ADCIM_MCSR_BUSY) ? 1 : 0,
		       (mcsr & ADCIM_MCSR_SEMFLAG_MASK)
				>> ADCIM_MCSR_SEMFLAG_SHIFT,
		       mcsr & ADCIM_MCSR_CHN_MASK,
		       fifo & ADCIM_FIFOSTS_ADC_ARBITER_IDLE ? 1 : 0,
		       fifo & ADCIM_FIFOSTS_FIFO_ERR ? 1 : 0,
		       fifo & ADCIM_FIFOSTS_CTR_MASK
#ifdef CONFIG_ARTINCHIP_ADCIM_DM
		       , sram_ctl & ADCDM_SRAM_MODE ? "Debug" : "Normal",
		       adcim->dm_cur_chan, sram_ctl & ADCDM_SRAM_SEL_MASK,
		       (rtp_cfg & ADCDM_RTP_CAL_VAL_MASK)
				>> ADCDM_RTP_CAL_VAL_SHIFT,
		       rtp_cfg & ADCDM_RTP_PDET,
		       (rtp_sts & ADCDM_RTP_DRV_MASK) >> ADCDM_RTP_DRV_SHIFT,
		       (rtp_sts & ADCDM_RTP_VPSEL_MASK)
				>> ADCDM_RTP_VPSEL_SHIFT,
		       rtp_sts & ADCDM_RTP_VNSEL_MASK
#endif
		       );
}
static DEVICE_ATTR_RO(status);

static ssize_t version_show(struct device *dev,
			    struct device_attribute *devattr, char *buf)
{
	int version = 0;

	version = readl(g_adcim_dev[AIC_ADCIM_ADC_14BIT_ID].regs + ADCIM_VERSION);

	return sprintf(buf, "%d.%d%d\n",
		       version >> 8, (version >> 4) & 0xF, version & 0xF);
}
static DEVICE_ATTR_RO(version);

static ssize_t calibration_show(struct device *dev,
				struct device_attribute *devattr,
				char *buf)
{
	int cal;
	struct adcim_dev *adcim = dev_get_drvdata(dev);

	mutex_lock(&user_lock);
	cal = readl(adcim->regs + ADCIM_CALCSR);
	mutex_unlock(&user_lock);

	return sprintf(buf, "Calibration Enable: %d\n Current value: %ld\n ADC ACQ: %ld\n",
		       (cal & ADCIM_CALCSR_CAL_EN) ? 0 : 1,
		       (cal & ADCIM_CALCSR_CALVAL_MASK) >> ADCIM_CALCSR_CALVAL_SHIFT,
		       (cal & ADCIM_CALCSR_ADC_ACQ_MASK) >> ADCIM_CALCSR_ADC_ACQ_SHIFT);
}

static ssize_t calibration_store(struct device *dev, struct device_attribute *devattr,
				 const char *buf, size_t count)
{
	int ret;
	unsigned long val = 0;

	ret = kstrtoul(buf, 0, &val);
	if (ret)
		return ret;

	ret = adcim_set_calibration(dev, val);
	if (ret)
		return ret;

	return count;
}
static DEVICE_ATTR_RW(calibration);

u16 adcim_get_cali_param(struct device *dev)
{
	u32 flag = 1;
	u32 data = 0;
	int count = 0;
	int max = 0;
	int min = 0;
	int i, val;
	u32 cal_array[ADCIM_CALCSR_NUM] = {0};
	struct adcim_dev *adcim = dev_get_drvdata(dev);
	void __iomem *regs = adcim->regs;

	for (i = 0; i < ADCIM_CALCSR_NUM; i++) {
		writel(0x87002f00, regs + ADCIM_CALCSR);//auto cal
		do {
			flag = readl(regs + ADCIM_CALCSR) & 0x80000000;
			count++;
			if (count > 10000) {
				dev_err(&adcim->pdev->dev, "Adcim auto calibration parameter acquisition timeout");
				return -1;
			}
		} while (flag);
		val = readl(regs + ADCIM_CALCSR) >> ADCIM_CALCSR_CALVAL_SHIFT;
		cal_array[i] = val & ADCIM_CALCSR_CALVAL_MASK;
		if (cal_array[i] > max)
			max = cal_array[i];

		if (i == 0)
			min = cal_array[0];
		else if (cal_array[i] < min)
			min = cal_array[i];

		data += cal_array[i];
	}
	g_adcim_caled_param = (data - min - max) / (ADCIM_CALCSR_NUM - 2);

	return 0;
}
EXPORT_SYMBOL(adcim_get_cali_param);

u16 adcim_auto_calibration(u16 *adc_val, struct device *dev)
{
	*adc_val = *adc_val + ADCIM_CAL_ADC_STANDARD_VAL - g_adcim_caled_param
		   + ADCIM_CAL_ADC_VAL_OFFSET;

	return 0;
}
EXPORT_SYMBOL(adcim_auto_calibration);

#ifdef CONFIG_ARTINCHIP_ADCIM_DM
static ssize_t dm_chan_show(struct device *dev,
			    struct device_attribute *devattr,
			    char *buf)
{
	struct adcim_dev *adcim = dev_get_drvdata(dev);

	return sprintf(buf, "Current chan: %d/%ld\n", adcim->dm_cur_chan,
		       readl(adcim->regs + ADCDM_SRAM_CTL)
		       & ADCDM_SRAM_SEL_MASK);
}

static ssize_t dm_chan_store(struct device *dev,
			     struct device_attribute *devattr,
			     const char *buf, size_t count)
{
	int ret;
	unsigned long val = 0;
	struct adcim_dev *adcim = dev_get_drvdata(dev);

	ret = kstrtoul(buf, 0, &val);
	if (ret)
		return 0;

	if (val >= adcim->chan_num) {
		dev_err(dev, "Invalid channel number %lu", val);
		return 0;
	}

	mutex_lock(&user_lock);
	adcim->dm_cur_chan = val;
	g_adcim_dev[adcim->id].dm_cur_chan = val;
	ret = readl(adcim->regs + ADCDM_SRAM_CTL);
	ret &= ~ADCDM_SRAM_SEL_MASK;
	ret |= val;
	writel(ret, adcim->regs + ADCDM_SRAM_CTL);
	mutex_unlock(&user_lock);

	return count;
}
static DEVICE_ATTR_RW(dm_chan);

static ssize_t rtp_down_store(struct device *dev,
			      struct device_attribute *devattr,
			      const char *buf, size_t count)
{
	int ret;
	unsigned long val = 0;
	struct adcim_dev *adcim = dev_get_drvdata(dev);

	ret = kstrtoul(buf, 0, &val);
	if (ret)
		return 0;

	mutex_lock(&user_lock);
	ret = readl(adcim->regs + ADCDM_RTP_CFG);
	if (val)
		ret &= ~ADCDM_RTP_PDET;
	else
		ret |= ADCDM_RTP_PDET;
	writel(ret, adcim->regs + ADCDM_RTP_CFG);
	mutex_unlock(&user_lock);

	return count;
}

static DEVICE_ATTR_WO(rtp_down);
#endif

static struct attribute *adcim_attr[] = {
	&dev_attr_status.attr,
	&dev_attr_calibration.attr,
	&dev_attr_version.attr,
#ifdef CONFIG_ARTINCHIP_ADCIM_DM
	&dev_attr_dm_chan.attr,
	&dev_attr_rtp_down.attr,
#endif
	NULL
};

#ifdef CONFIG_ARTINCHIP_ADCIM_DM

static void adcdm_sram_clear(int adc_id, u32 chan)
{
	u32 val = 0;
	void __iomem *regs = g_adcim_dev[adc_id].regs;

	mutex_lock(&user_lock);

	val = readl(regs + ADCDM_SRAM_CTL);
	val |= ADCDM_SRAM_CLR_MASK;
	writel(val, regs + ADCDM_SRAM_CTL);

	mutex_unlock(&user_lock);
}

static void adcdm_sram_mode(int adc_id, enum adcdm_sram_mode mode)
{
	u32 val = 0;
	void __iomem *regs = g_adcim_dev[adc_id].regs;

	mutex_lock(&user_lock);

	val = readl(regs + ADCDM_SRAM_CTL);
	if (mode)
		val |= mode << ADCDM_SRAM_MODE_SHIFT;
	else
		val &= ~ADCDM_SRAM_MODE;

	writel(val, regs + ADCDM_SRAM_CTL);
	mutex_unlock(&user_lock);
}

static void adcdm_sram_select(int adc_id, u32 chan)
{
	u32 val = 0;
	void __iomem *regs = g_adcim_dev[adc_id].regs;

	mutex_lock(&user_lock);

	val = readl(regs + ADCDM_SRAM_CTL);
	val &= ~ADCDM_SRAM_SEL_MASK;
	val |= chan;
	writel(val, regs + ADCDM_SRAM_CTL);

	mutex_unlock(&user_lock);
}

static ssize_t adcdm_sram_write(struct file *filp, struct kobject *kobj,
				struct bin_attribute *attr, char *buf,
				loff_t offset, size_t count)
{
	u32 i;
	int *data = (int *)buf;
	int adc_id = ((struct adcim_dev *)attr->private)->id;
	struct adcim_dev *adcim = (struct adcim_dev *)attr->private;
	struct device *dev = &adcim->pdev->dev;

	if (count + offset > ADCDM_SRAM_SIZE)
		return 0;

	adcdm_sram_mode(adc_id, ADCDM_DEBUG_MODE);
	adcdm_sram_select(adc_id, g_adcim_dev[adc_id].dm_cur_chan);

	for (i = 0; i < count / 4; i++) {
		writel(i, g_adcim_dev[adc_id].regs + ADCDM_SRAM_ADDR);
		writel(*data++, g_adcim_dev[adc_id].regs + ADCDM_SRAM_DATA);
		dev_dbg(dev, "[%d]data %d\n", i, readl(g_adcim_dev[adc_id].regs + ADCDM_SRAM_DATA));
	}
	writel(0, g_adcim_dev[adc_id].regs + ADCDM_SRAM_ADDR);
	adcdm_sram_mode(adc_id, ADCDM_NORMAL_MODE);
	for (i = 0; i < adcim->chan_num; i++)
		adcdm_sram_clear(adc_id, i);

	return count;
}

static struct bin_attribute sram_attr[] = {
	{
	.attr = {.name = "sram0", .mode = (0200)},
	.read = NULL,
	.private = NULL,
	.write = adcdm_sram_write,
	.mmap = NULL,
	},
	{
	.attr = {.name = "sram1", .mode = (0200)},
	.read = NULL,
	.private = NULL,
	.write = adcdm_sram_write,
	.mmap = NULL,
	}
};

#endif // end of CONFIG_ARTINCHIP_ADCIM_DM

static int adcim_parse_dt(struct adcim_dev *adcim)
{
	struct device *dev = &adcim->pdev->dev;
	struct device_node *np = dev->of_node;
	int ret = 0;

	ret = of_property_read_u32(np, "aic,adcim-id", &adcim->id);
	if (ret)
		return 0;

	ret = of_property_read_u32(np, "num-channels", &adcim->chan_num);
	if (ret) {
		dev_err(dev, "Failed to parse num-channels\n");
		return -1;
	}

	adcim->adc_14bit = of_property_read_bool(np, "aic,adc-14bit");

	dev_info(dev, "ADCIM mode: %s, channel number: %d\n",
		 adcim->adc_14bit ? "14bit" : "12bit", adcim->chan_num);
	return 0;
}

static int adcim_probe(struct platform_device *pdev)
{
	int ret;
	struct adcim_dev *adcim;

	adcim = devm_kzalloc(&pdev->dev, sizeof(struct adcim_dev), GFP_KERNEL);
	if (!adcim)
		return -ENOMEM;
	adcim->pdev = pdev;

	adcim->regs = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(adcim->regs))
		return PTR_ERR(adcim->regs);

	adcim->clk = devm_clk_get(&pdev->dev, NULL);
	if (IS_ERR(adcim->clk)) {
		dev_err(&pdev->dev, "no clock defined\n");
		return PTR_ERR(adcim->clk);
	}

	ret = device_property_read_u32(&pdev->dev, "clock-frequency", &adcim->rate);
	if (ret)
		adcim->rate = AIC_ADCIM_DEFAULT_CLOCK;
	clk_set_rate(adcim->clk, adcim->rate);

	ret = clk_prepare_enable(adcim->clk);
	if (ret)
		return ret;

	adcim->rst = devm_reset_control_get_optional_shared(&pdev->dev, NULL);
	if (IS_ERR(adcim->rst)) {
		ret = PTR_ERR(adcim->rst);
		goto disable_clk;
	}
	reset_control_deassert(adcim->rst);

	adcim->attrs.attrs = adcim_attr;
	ret = sysfs_create_group(&pdev->dev.kobj, &adcim->attrs);
	if (ret)
		goto disable_rst;

	if (adcim_parse_dt(adcim))
		goto disable_rst;

#ifdef CONFIG_ARTINCHIP_ADCIM_DM
	sram_attr[adcim->id].private = adcim;
	ret = device_create_bin_file(&pdev->dev, &sram_attr[adcim->id]);
	if (ret)
		goto disable_rst;
#endif

	adcim->usr_cnt = 0;
	adcim_enable(adcim->regs);
	platform_set_drvdata(pdev, adcim);

	g_adcim_dev[adcim->id] = *adcim;
	dev_info(&pdev->dev, "ArtInChip ADCIM%d Loaded\n", adcim->id);
	adcim_set_dcalmask(adcim);
	//adcim_get_cali_param();
	return 0;

disable_rst:
	reset_control_assert(adcim->rst);
disable_clk:
	clk_disable_unprepare(adcim->clk);
	return ret;
}

static int adcim_remove(struct platform_device *pdev)
{
	struct adcim_dev *adcim = platform_get_drvdata(pdev);

#ifdef CONFIG_ARTINCHIP_ADCIM_DM
	for (int i = 0; i < ADCIM_ADC_TYPE_NUM; i++)
		device_remove_bin_file(&pdev->dev, &sram_attr[i]);
#endif

	mutex_lock(&user_lock);
	if (adcim->usr_cnt == 0) {
		reset_control_assert(adcim->rst);
		clk_disable_unprepare(adcim->clk);
	}
	mutex_unlock(&user_lock);
	return 0;
}

static const struct of_device_id aic_adcim_dt_ids[] = {
	{.compatible = "artinchip,aic-adcim-v1.2"},
	{}
};
MODULE_DEVICE_TABLE(of, aic_adcim_dt_ids);

static struct platform_driver adcim_driver = {
	.driver		= {
		.name	= "adcim",
		.of_match_table	= of_match_ptr(aic_adcim_dt_ids),
	},
	.probe		= adcim_probe,
	.remove		= adcim_remove,
};

/* Must init ADCIM before GPAI/THS/RTP, so use postcore_initcall() */
static int __init adcim_init(void)
{
	return platform_driver_register(&adcim_driver);
}
postcore_initcall(adcim_init);

MODULE_AUTHOR("Siyao Li <siyao.li@artinchip.com>");
MODULE_DESCRIPTION("ADCIM driver of ArtInChip SoC");
MODULE_LICENSE("GPL");
MODULE_ALIAS("platform:adcim");
