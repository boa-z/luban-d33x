// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2021-2026, ArtInChip Technology Co., Ltd
 * Author:	Dehuang Wu <dehuang.wu@artinchip.com>
 * 		Matteo <duanmt@artinchip.com>
 *		Weijie Ding <weijie.ding@artinchip.com>
 */
#include <linux/clk.h>
#include <linux/io.h>
#include <linux/delay.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/rtc.h>
#include <linux/time64.h>
#include <linux/of.h>
#ifdef CONFIG_ARTINCHIP_WRI
#include <linux/reboot-reason.h>
#endif
#include <linux/gpio.h>
#include <linux/of_gpio.h>
#include <linux/pm_wakeirq.h>
#include <linux/iopoll.h>
#include <linux/uaccess.h>
#include <linux/workqueue.h>

#define AIC_RTC_NAME			"aic-rtc"

#define RTC_REG_CTL			(0x0000)
#define RTC_REG_INIT			(0x0004)
#define RTC_REG_IRQ_EN			(0x0008)
#define RTC_REG_IRQ_STA			(0x000C)
#define RTC_IO1_CFG			(0x0010)
#ifndef CONFIG_RTC_DRV_ARTINCHIP_V20
#define RTC_SLEEP_CFG			(0x0014)
#endif
#define RTC_REG_TIME0			(0x0020)
#define RTC_REG_TIME1			(0x0024)
#define RTC_REG_TIME2			(0x0028)
#define RTC_REG_TIME3			(0x002C)
#define RTC_REG_ALARM0			(0x0030)
#define RTC_REG_ALARM1			(0x0034)
#define RTC_REG_ALARM2			(0x0038)
#define RTC_REG_ALARM3			(0x003C)
#define RTC_REG_CALI0			(0x0040)
#define RTC_REG_CALI1			(0x0044)
#define RTC_REG_ANALOG0			(0x0050)
#define RTC_REG_ANALOG1			(0x0054)
#define RTC_REG_ANALOG2			(0x0058)
#define RTC_REG_ANALOG3			(0x005C)
#ifdef CONFIG_RTC_DRV_ARTINCHIP_V20
#define RTC_REG_ANALOG4			(0x0060)
#define RTC_REG_GPIO_CFG		(0x00EC)
#endif
#define RTC_REG_WR_EN			(0x00FC)
#ifdef CONFIG_RTC_DRV_ARTINCHIP_V20
#define RTC_REG_BOOT_INFO		(0x0100)
#define RTC_REG_SYSBAK			(0x0104)
#define RTC_REG_WAKEUP_STATUS		(0x0110)
#else
#define RTC_REG_WAKEUP_ADDR		(0x0110)	// 0x110 ~ 0x11C
#define RTC_REG_SYSBAK			(0x0120)	// 0x120 ~ 0x12C
#define RTC_REG_WAKEUP_STATUS		(0x0130)
#define RTC_REG_BOOT_INFO		(0x0134)
#endif
#define RTC_REG_TCNT			(0x0800)
#define RTC_REG_32K_DET			(0x0804)
#ifndef CONFIG_RTC_DRV_ARTINCHIP_V20
#define RTC_REG_32K_IRQ_EN		(0x0808)
#define RTC_REG_32K_IRQ_STA		(0x080C)
#define RTC_REG_RW_CFG			(0x0828)
#define RTC_REG_RW_STA			(0x082C)
#endif
#define RTC_REG_VER			(0x08FC)

#define RTC_CTL_IO_OUTPUT_ENABLE	1
#define RTC_CTL_IO_ALARM_OUTPUT		2
#define RTC_CTL_IO_32K_CLK_OUTPUT	3
#define RTC_CTL_IO_SEL_SHIFT		4
#define RTC_CTL_IO_SEL_MASK		GENMASK(5, 4)
#define RTC_CTL_IO_SEL(x)		(((x) & 0x3) << RTC_CTL_IO_SEL_SHIFT)
#define RTC_CTL_IO0_CFG			BIT(6)
#define RTC_CTL_ALARM_EN		BIT(2)
#define RTC_CTL_ALARM_OUT_EN		BIT(3)
#define RTC_CTL_TCLK_SEL		BIT(1)
#define RTC_CTL_TCNT_EN			BIT(0)

#define RTC_INIT_TCLK_RST		BIT(1)

#define RTC_IO1_TRIG_SEL		BIT(2)
#define RTC_IO1_TRIG_OUT_EN		BIT(1)
#define RTC_IO1_TRIG_EN			BIT(0)
#define LOW_LEVEL_TRIG_MODE		0
#define HIGH_LEVEL_TRIG_MODE		1
#define RISE_LEVEL_TRIG_MODE		2
#define DOWN_LEVEL_TRIG_MODE		3

#define RTC_IRQ_32K_ERR_EN		BIT(2)
#define RTC_IRQ_ALARM_EN		BIT(0)

#define RTC_IRQ_STA_32K_ERR		BIT(2)
#define RTC_IRQ_STA_ALARM_IO		BIT(1)
#define RTC_IRQ_STA_ALARM		BIT(0)

#ifndef CONFIG_RTC_DRV_ARTINCHIP_V20
#define RTC_SLEEP_START			BIT(4)
#endif

#define RTC_CAL1_FAST_DIR		BIT(7)

#define RTC_ANA2_XTAL32K_ITURN_MASK	GENMASK(7, 5)
#define RTC_ANA2_XTAL32K_ITURN_SHIFT	5
#define RTC_ANA2_XTAL32K_START		BIT(4)
#define RTC_ANA2_XTAL32K_DRV_MASK	GENMASK(3, 1)
#define RTC_ANA2_XTAL32K_DRV_SHIFT	1
#define RTC_ANA2_XTAL32K_EN		BIT(0)

#define RTC_32K_DET_EN			BIT(0)

#define RTC_WR_EN_KEY			0xAC

#define RTC_DRV_TIMEOUT			msecs_to_jiffies(2000)
#define RTC_32K_FREQ			(32 * 1024 * 100)

#define RTC_WRITE_ENABLE(base)	writeb(RTC_WR_EN_KEY, (base) + RTC_REG_WR_EN)
#define RTC_WRITE_DISABLE(base)	writeb(0, (base) + RTC_REG_WR_EN)
#define RTC_WRITEB(val, reg, base) \
	do { \
		RTC_WRITE_ENABLE(base); \
		writeb((val) & 0xFF, (base) + (reg)); \
		RTC_WRITE_DISABLE(base); \
	} while (0)
#define RTC_WRITEL(val, reg, base) \
	do { \
		RTC_WRITE_ENABLE(base); \
		writeb((val) & 0xFF, (base) + (reg)); \
		writeb(((val) >> 8) & 0xFF, (base) + (reg) + 0x4); \
		writeb(((val) >> 16) & 0xFF, (base) + (reg) + 0x8); \
		writeb(((val) >> 24) & 0xFF, (base) + (reg) + 0xC); \
		RTC_WRITE_DISABLE(base); \
	} while (0)
#define RTC_READL(reg, base)	(readb((base) + (reg)) \
				| (readb((base) + (reg) + 0x4) << 8) \
				| (readb((base) + (reg) + 0x8) << 16) \
				| (readb((base) + (reg) + 0xC) << 24))

#define RTC_REBOOT_REASON_MASK		GENMASK(7, 4)
#define RTC_REBOOT_REASON_SHIFT		4

struct aic_rtc_dev {
	void __iomem *base;
	struct rtc_device *rtc_dev;
	struct attribute_group attrs;
	struct clk *clk;
	u32  clk_rate;
	u32  clk_drv;
	int  irq;
	bool alarm_io;
	bool output_32k;
	bool use_xtal;
	bool cal_fast;
	s32  cal_val;
	s32  pwkey_gpio;

	struct work_struct det_work;
	struct completion complete;
	/* Counting epoch: 00:00:00 UTC of the date given by the DTS
	 * "start-year"/"start-month"/"start-day" properties
	 */
	time64_t epoch_secs;
};

static ssize_t status_show(struct device *dev,
			   struct device_attribute *devattr, char *buf)
{
	struct aic_rtc_dev *chip = dev_get_drvdata(dev);
	void __iomem *base = chip->base;
	u32 ver = readl(base + RTC_REG_VER);
	u32 ctl = readl(base + RTC_REG_CTL);

	return sprintf(buf, "In RTC V%d.%02d:\n"
		       "Module Enable: %d\n"
		       "Alarm Enable: %d, Output alarm IO: %d/%d, Output 32K: %d\n"
		       "Clock rate: %d, Driver: %d\n"
		       "Calibration %s, Value: %d\n",
		       ver >> 8, ver & 0xFF, (u32)(ctl & RTC_CTL_TCNT_EN),
		       ctl & RTC_CTL_ALARM_EN ? 1 : 0,
		       (u32)(ctl & RTC_CTL_IO_SEL_MASK) >> RTC_CTL_IO_SEL_SHIFT,
		       chip->alarm_io, chip->output_32k,
		       chip->clk_rate, chip->clk_drv,
		       chip->cal_fast ? "Fast" : "Slow", chip->cal_val);
}
static DEVICE_ATTR_RO(status);

static void aic_rtc_low_power(struct aic_rtc_dev *chip)
{
	RTC_WRITEB(0x20, RTC_REG_ANALOG0, chip->base);
	RTC_WRITEB(0x28, RTC_REG_ANALOG1, chip->base);
	if (chip->use_xtal)
		RTC_WRITEB(0x2f, RTC_REG_ANALOG2, chip->base);
}

static void aic_rtc_set_32k_drv(void __iomem *base, u8 drv)
{
	u8 val = 0;

	/* drv is the XTAL32K_ITURN level, in range 0 ~ 7 */
	val = readb(base + RTC_REG_ANALOG2);
	val &= ~RTC_ANA2_XTAL32K_ITURN_MASK;
	val |= (drv << RTC_ANA2_XTAL32K_ITURN_SHIFT) &
		RTC_ANA2_XTAL32K_ITURN_MASK;
	RTC_WRITEB(val, RTC_REG_ANALOG2, base);
}

static void aic_rtc_enable_32k(void __iomem *base, bool enable)
{
	u8 val = 0;

	val = readb(base + RTC_REG_ANALOG2);
	if (enable) {
		if (val & RTC_ANA2_XTAL32K_EN)
			return;

		val |= RTC_ANA2_XTAL32K_DRV_MASK;
		val |= RTC_ANA2_XTAL32K_START;
		RTC_WRITEB(val, RTC_REG_ANALOG2, base);

		val |= RTC_ANA2_XTAL32K_EN;
		RTC_WRITEB(val, RTC_REG_ANALOG2, base);

		usleep_range(5000, 10000);
		val &= ~RTC_ANA2_XTAL32K_START;
	} else {
		val &= ~RTC_ANA2_XTAL32K_EN;
	}

	RTC_WRITEB(val, RTC_REG_ANALOG2, base);
}

static void aic_rtc_enable_32k_det(void __iomem *base, bool enable)
{
#ifndef CONFIG_RTC_DRV_ARTINCHIP_V21
	u32 val = 0;

	val = readl(base + RTC_REG_32K_DET);
	if (enable)
		val |= RTC_32K_DET_EN;
	else
		val &= ~RTC_32K_DET_EN;
	writel(val, base + RTC_REG_32K_DET);
#endif
}

#ifndef CONFIG_RTC_DRV_ARTINCHIP_V20
static void aic_rtc_wait_32k_stable(void __iomem *base)
{
	u32 stable = 0;
	u32 retry = 500; /* up to ~500ms */
	u32 status;

	aic_rtc_enable_32k_det(base, true);

	while (retry--) {
		status = readl(base + RTC_REG_32K_IRQ_STA);
		 if (status & RTC_IRQ_STA_32K_ERR) {
			/* clear irq status */
			writel(status, base + RTC_REG_32K_IRQ_STA);
		 } else if (++stable >= 3) {
			return;
		 }
		 usleep_range(1000, 2000);
	}

}

static void aic_rtc_det_work_fn(struct work_struct *work)
{
	struct aic_rtc_dev *chip =
		container_of(work, struct aic_rtc_dev, det_work);

	aic_rtc_wait_32k_stable(chip->base);

	writel(RTC_IRQ_STA_32K_ERR, chip->base + RTC_REG_32K_IRQ_EN);
}
#endif

static void aic_rtc_switch_to_xtal_clk(void __iomem *base)
{
#ifndef CONFIG_RTC_DRV_ARTINCHIP_V20
	u8 val;

	/* The reset value selects internal OSC32K. Switch to the external
	 * 32.768K crystal as the time base before configuring any other
	 * RTC registers, as recommended by the RTC manual.
	 */
	RTC_WRITEB(RTC_INIT_TCLK_RST, RTC_REG_INIT, base);
	val = readb(base + RTC_REG_CTL);
	val &= ~RTC_CTL_TCLK_SEL;
	RTC_WRITEB(val, RTC_REG_CTL, base);
	RTC_WRITEB(0, RTC_REG_INIT, base);
#endif
}

static ssize_t driver_capability_show(struct device *dev,
				      struct device_attribute *devattr,
				      char *buf)
{
	struct aic_rtc_dev *chip = dev_get_drvdata(dev);
	void __iomem *base = chip->base;
	s8 drv[50] = "";
	s8 sta[50] = "";
	u32 i;
#ifdef CONFIG_RTC_DRV_ARTINCHIP_V20
	u8 irq_en = 0;
#endif

	reinit_completion(&chip->complete);

#ifdef CONFIG_RTC_DRV_ARTINCHIP_V20
	irq_en = readb(base + RTC_REG_IRQ_EN);
	RTC_WRITEB(irq_en | RTC_IRQ_32K_ERR_EN, RTC_REG_IRQ_EN, base);
#else
	if (!chip->use_xtal)
		return sprintf(buf,
			       "The status of RTC driver:\n"
			       "No XTAL32K on this board (internal OSC32K)\n");
#endif

	for (i = 0; i <= (RTC_ANA2_XTAL32K_ITURN_MASK >>
			  RTC_ANA2_XTAL32K_ITURN_SHIFT); i++) {
		aic_rtc_set_32k_drv(base, i);

		aic_rtc_enable_32k_det(base, true);

		sprintf(drv + strlen(drv), " %2d", i);
		if (!wait_for_completion_timeout(&chip->complete,
						 RTC_DRV_TIMEOUT)) {
			pr_debug("32K-clk ITURN %d is OK\n", i);
			sprintf(sta + strlen(sta), " OK");
		} else {
			pr_debug("32k-clk ITURN %d is failure\n", i);
			sprintf(sta + strlen(sta), "  -");
		}
	}

#ifdef CONFIG_RTC_DRV_ARTINCHIP_V20
	aic_rtc_enable_32k_det(base, false);
	RTC_WRITEB(irq_en, RTC_REG_IRQ_EN, base);
#endif

	return sprintf(buf, "The status of RTC driver:\nDriver%s\nStatus%s\n",
		       drv, sta);
}
static DEVICE_ATTR_RO(driver_capability);

static struct attribute *aic_rtc_attr[] = {
	&dev_attr_status.attr,
	&dev_attr_driver_capability.attr,
	NULL
};

static void aic_rtc_enable(struct aic_rtc_dev *chip, u32 enable)
{
	u8 val = 0;

	if (chip->use_xtal)
		aic_rtc_enable_32k(chip->base, true);

	val = readb(chip->base + RTC_REG_CTL);
	if (enable)
		val |= RTC_CTL_TCNT_EN;
	else
		val &= ~RTC_CTL_TCNT_EN;
	RTC_WRITEB(val, RTC_REG_CTL, chip->base);
}

static int aic_rtc_read_time(struct device *dev, struct rtc_time *tm)
{
	struct aic_rtc_dev *chip = dev_get_drvdata(dev);
	u32 time;
	int err;

	/* TCNT lives in the 32K clock domain: reads return all-1s before
	 * oscillation starts or during domain glitches (transient state).
	 * Power-on init finishes in probe; keep this a pure read — on
	 * failure just return the error, do not touch registers.
	 */
	err = readl_poll_timeout(chip->base + RTC_REG_TCNT, time,
				time != U32_MAX, 1000, 50000);
	if (err) {
		dev_warn_ratelimited(dev, "32K clk not ready, date is invalid\n");
		return -EINVAL;
	}

	/* HW counter counts from the start-year epoch; add epoch_secs
	 * back to get the real wall-clock time.
	 */
	rtc_time64_to_tm(chip->epoch_secs + (time64_t)time, tm);
	dev_dbg(dev, "Get RTC time: %04d-%02d-%02d %02d:%02d:%02d\n",
		tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday,
		tm->tm_hour, tm->tm_min, tm->tm_sec);
	return 0;
}

static int aic_rtc_set_time(struct device *dev, struct rtc_time *tm)
{
	struct aic_rtc_dev *chip = dev_get_drvdata(dev);
	time64_t secs;
	u32 time = 0;

	secs = rtc_tm_to_time64(tm);
	if (secs < chip->epoch_secs ||
	    secs > chip->epoch_secs + (time64_t)U32_MAX)
		return -ERANGE;

	aic_rtc_enable(chip, 0);
	/* Value written to HW = real seconds - epoch (inverse of read_time) */
	time = (u32)(secs - chip->epoch_secs);
	RTC_WRITEL(time, RTC_REG_TIME0, chip->base);
	RTC_WRITEB(1, RTC_REG_INIT, chip->base);
	aic_rtc_enable(chip, 1);

	dev_dbg(dev, "Set RTC time: %04d-%02d-%02d %02d:%02d:%02d\n",
		tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday,
		tm->tm_hour, tm->tm_min, tm->tm_sec);
	return 0;
}

static int aic_rtc_read_alarm(struct device *dev, struct rtc_wkalrm *alarm)
{
	struct aic_rtc_dev *chip = dev_get_drvdata(dev);
	u32 alarm_time, now;

	/* get alarm target time */
	alarm_time = RTC_READL(RTC_REG_ALARM0, chip->base);
	rtc_time64_to_tm(chip->epoch_secs + (time64_t)alarm_time, &alarm->time);

	/* check if alarm has triggered */
	now = readl(chip->base + RTC_REG_TCNT);
	alarm->pending = alarm_time <= now;
	alarm->enabled = readb(chip->base + RTC_REG_IRQ_EN) & RTC_IRQ_ALARM_EN;

	return 0;
}

static int aic_rtc_alarm_irq_enable(struct device *dev, unsigned int enabled)
{
	struct aic_rtc_dev *chip = dev_get_drvdata(dev);

	/* 32K_ERR IRQ is enabled only during the driver_capability test */
	RTC_WRITEB(enabled ? RTC_IRQ_ALARM_EN : 0,
		   RTC_REG_IRQ_EN, chip->base);
	return 0;
}

static int aic_rtc_set_alarm(struct device *dev, struct rtc_wkalrm *alarm)
{
	struct aic_rtc_dev *chip = dev_get_drvdata(dev);
	time64_t alarm_time;
	u32 value;

	/* First, disable alarm */
	value = readb(chip->base + RTC_REG_CTL);
	value &= ~(RTC_CTL_ALARM_EN | RTC_CTL_ALARM_OUT_EN);
	RTC_WRITEB(value, RTC_REG_CTL, chip->base);

	/* set alarm time value: same counting epoch as read_alarm/set_time */
	alarm_time = rtc_tm_to_time64(&alarm->time);
	RTC_WRITEL((u32)(alarm_time - chip->epoch_secs), RTC_REG_ALARM0,
		   chip->base);
	dev_dbg(dev, "Set a alarm(%d): %04d-%02d-%02d %02d:%02d:%02d\n",
		alarm->enabled,
		alarm->time.tm_year + 1900, alarm->time.tm_mon + 1,
		alarm->time.tm_mday, alarm->time.tm_hour,
		alarm->time.tm_min, alarm->time.tm_sec);

	/* Then, enable the alarm only if requested */
	if (alarm->enabled) {
		/* ALARM_OUT_EN routes the alarm to RTC_IO0 */
		value |= RTC_CTL_ALARM_EN | RTC_CTL_ALARM_OUT_EN;
		RTC_WRITEB(value, RTC_REG_CTL, chip->base);
		aic_rtc_alarm_irq_enable(dev, 1);
	} else {
		aic_rtc_alarm_irq_enable(dev, 0);
	}

	return 0;
}

static int aic_rtc_ioctl(struct device *dev, unsigned int cmd,
			 unsigned long arg)
{
	struct aic_rtc_dev *chip = dev_get_drvdata(dev);
	u32 user = 0;
	u32 sta;

	switch (cmd) {
	case RTC_VL_READ:
		/* Report the 32K time-base health */
#ifndef CONFIG_RTC_DRV_ARTINCHIP_V20
		sta = readl(chip->base + RTC_REG_32K_IRQ_STA) |
		      readb(chip->base + RTC_REG_IRQ_STA);
#else
		sta = readb(chip->base + RTC_REG_IRQ_STA);
#endif
		if ((sta & RTC_IRQ_STA_32K_ERR) ||
		    readl(chip->base + RTC_REG_TCNT) == U32_MAX)
			user |= RTC_VL_DATA_INVALID;

		return put_user(user, (u32 __user *)arg);

	case RTC_VL_CLR:
		/* Clear the latched 32K error status (write-1-to-clear). */
#ifndef CONFIG_RTC_DRV_ARTINCHIP_V20
		writel(RTC_IRQ_STA_32K_ERR, chip->base + RTC_REG_32K_IRQ_STA);
#endif
		RTC_WRITEB(RTC_IRQ_STA_32K_ERR, RTC_REG_IRQ_STA, chip->base);
		return 0;

	default:
		return -ENOIOCTLCMD;
	}
}

static const struct rtc_class_ops aic_rtc_ops = {
	.read_time		= aic_rtc_read_time,
	.set_time		= aic_rtc_set_time,
	.read_alarm		= aic_rtc_read_alarm,
	.set_alarm		= aic_rtc_set_alarm,
	.alarm_irq_enable	= aic_rtc_alarm_irq_enable,
	.ioctl			= aic_rtc_ioctl,
};

static irqreturn_t aic_rtc_irq(int irq, void *dev_id)
{
	struct aic_rtc_dev *chip = (struct aic_rtc_dev *)dev_id;
	struct device *dev = &chip->rtc_dev->dev;
	irqreturn_t ret = IRQ_NONE;
	u8 val, ctl;
	u32 sta32k = 0;

	val = readb(chip->base + RTC_REG_IRQ_STA);
	RTC_WRITEB(val, RTC_REG_IRQ_STA, chip->base);
#ifndef CONFIG_RTC_DRV_ARTINCHIP_V20
	sta32k = readl(chip->base + RTC_REG_32K_IRQ_STA);
	writel(sta32k, chip->base + RTC_REG_32K_IRQ_STA);
#endif
	dev_dbg(dev, "IRQ status %#x/%#x\n", val, sta32k);
	if ((val | sta32k) & RTC_IRQ_STA_32K_ERR) {
		dev_warn_ratelimited(dev, "The 32K clk is abnormally slow");
		complete(&chip->complete);
		ret = IRQ_HANDLED;
	}

	if (val & RTC_IRQ_STA_ALARM) {
		/* One-shot alarm: clear ALARM_EN */
		ctl = readb(chip->base + RTC_REG_CTL);
		ctl &= ~RTC_CTL_ALARM_EN;
		RTC_WRITEB(ctl, RTC_REG_CTL, chip->base);

		rtc_update_irq(chip->rtc_dev, 1, RTC_AF | RTC_IRQF);
		ret = IRQ_HANDLED;
	}

	return ret;
}

/* calibrate: (100 * 1024 * 1024 + cval)/( freq / 32) = 100 * 1024
 * freq = 100 * actual OSC frequency
 */
static void aic_rtc_cali(struct aic_rtc_dev *chip)
{
	s32 cval = 0;

	if (chip->clk_rate == RTC_32K_FREQ)
		return; /* It's perfect, need not calibrate */

	cval = 100 * 1024 * 1024 - chip->clk_rate * 32;
	if (chip->clk_rate > RTC_32K_FREQ)
		cval -= 50;
	else
		cval += 50;

	cval /= 100;
	/* CALI_VAL is 10-bit, keep it in the valid range 0 ~ 1023 */
	if (cval > 1023)
		cval = 1023;
	else if (cval < -1023)
		cval = -1023;
	dev_dbg(&chip->rtc_dev->dev, "Calibration %d(clk %d)",
		cval, chip->clk_rate);
	chip->cal_val = cval;
	if (cval > 0) {
		cval |= RTC_CAL1_FAST_DIR << 8;
		chip->cal_fast = true;
	} else {
		cval = -cval;
	}

	RTC_WRITEB(cval >> 8, RTC_REG_CALI1, chip->base);
	RTC_WRITEB(cval & 0xFF, RTC_REG_CALI0, chip->base);
}

static int aic_rtc_parse_dt(struct device *dev, struct aic_rtc_dev *chip)
{
	u8 val = 0;
	u32 ret = 0;
	struct device_node *np = dev->of_node;

	chip->use_xtal = of_property_read_bool(np, "aic,use-xtal32k");
#ifdef CONFIG_RTC_DRV_ARTINCHIP_V20
	chip->use_xtal = true; /* V2.0 only has XTAL32K */
#endif
	if (chip->use_xtal)
		aic_rtc_switch_to_xtal_clk(chip->base);

	chip->alarm_io = of_property_read_bool(np, "aic,alarm-io-output");
	if (chip->alarm_io) {
		/* Use power-gpios to replace alarm_io, if power on by alarm */
		chip->pwkey_gpio = of_get_named_gpio(np, "power-gpios", 0);
		if (gpio_is_valid(chip->pwkey_gpio)) {
			gpio_direction_output(chip->pwkey_gpio, 1);
			dev_info(dev, "Set power-gpios on.\n");
		}

		/* Check & clean poweroff alarm status */
		val = readb(chip->base + RTC_REG_IRQ_STA);
		if (val) {
			dev_dbg(dev, "IRQ_STA is %#x\n", val);
			RTC_WRITEB(val, RTC_REG_IRQ_STA, chip->base);
			if (val & RTC_IRQ_STA_ALARM_IO)
				dev_info(dev, "Powered by RTC alarm.\n");
		}

		/* RTC_IO0 = alarm/wakeup output */
		val = readb(chip->base + RTC_REG_CTL);
		val |= RTC_CTL_IO0_CFG | RTC_CTL_IO_SEL(RTC_CTL_IO_ALARM_OUTPUT);
		RTC_WRITEB(val, RTC_REG_CTL, chip->base);
	} else {
		chip->output_32k =  of_property_read_bool(np,
							  "aic,32k-io-output");
		if (chip->output_32k) {
			val = readb(chip->base + RTC_REG_CTL);
			val |= RTC_CTL_IO0_CFG |
			       RTC_CTL_IO_SEL(RTC_CTL_IO_32K_CLK_OUTPUT);
			RTC_WRITEB(val, RTC_REG_CTL, chip->base);
		}
	}

	ret = of_property_read_u32(np, "clock-rate", &chip->clk_rate);
	if (ret) {
		if (chip->use_xtal)
			dev_warn(dev, "Can't parse RTC clock-rate\n");
	} else if (chip->use_xtal) {
		aic_rtc_cali(chip);
	}

	ret = of_property_read_u32(np, "aic,clock-driver", &chip->clk_drv);
	if (ret) {
		if (chip->use_xtal)
			dev_warn(dev, "Can't parse RTC 32K clock driver\n");
	} else if (chip->use_xtal) {
		aic_rtc_set_32k_drv(chip->base, chip->clk_drv);
	}

	if (of_property_read_bool(np, "wakeup-source")) {
		device_init_wakeup(dev, true);
		dev_pm_set_wake_irq(dev, chip->irq);
	}

	/*
	 * the RTC core already parsed the DT
	 * "start-year"/"start-month"/"start-day" in devm_rtc_allocate_device()
	 */
	chip->epoch_secs = chip->rtc_dev->start_secs;

	return 0;
}

static void aic_rtc_clk_disable(void *data)
{
	struct clk *clk = data;

	clk_disable_unprepare(clk);
}

#ifndef CONFIG_RTC_DRV_ARTINCHIP_V20
static void aic_rtc_cancel_det_work(void *data)
{
    cancel_work_sync(&((struct aic_rtc_dev *)data)->det_work);
}
#endif

static int aic_rtc_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct aic_rtc_dev *chip;
	struct resource *res;
	int ret;
	u32 tcnt;

	chip = devm_kzalloc(dev, sizeof(*chip), GFP_KERNEL);
	if (!chip)
		return -ENOMEM;

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	chip->base = devm_ioremap_resource(&pdev->dev, res);
	if (IS_ERR(chip->base))
		return PTR_ERR(chip->base);

	init_completion(&chip->complete);

	chip->rtc_dev = devm_rtc_allocate_device(dev);
	if (IS_ERR(chip->rtc_dev)) {
		dev_err(dev, "Failed to allocate RTC device\n");
		return PTR_ERR(chip->rtc_dev);
	}

	chip->clk = devm_clk_get(dev, NULL);
	if (IS_ERR(chip->clk)) {
		dev_err(dev, "Failed to get RTC clock\n");
		return PTR_ERR(chip->clk);
	}

	ret = clk_prepare_enable(chip->clk);
	if (ret) {
		dev_err(dev, "Failed to enable RTC clock\n");
		return ret;
	}

	ret = devm_add_action_or_reset(dev, aic_rtc_clk_disable, chip->clk);
	if (ret) {
		dev_err(dev, "Failed to register RTC clk disable action\n");
		return ret;
	}

	ret = platform_get_irq(pdev, 0);
	if (ret < 0) {
		dev_err(dev, "Failed to get RTC IRQ\n");
		return ret;
	}

	chip->irq = ret;
	ret = devm_request_irq(dev, chip->irq, aic_rtc_irq, 0, AIC_RTC_NAME,
			       chip);
	if (ret < 0) {
		dev_err(dev, "Failed to request RTC IRQ\n");
		return ret;
	}

	aic_rtc_parse_dt(dev, chip);

	chip->attrs.attrs = aic_rtc_attr;
	ret = devm_device_add_group(dev, &chip->attrs);
	if (ret) {
		dev_err(dev, "Failed to create RTC sysfs\n");
		return ret;
	}

	aic_rtc_enable(chip, 1);

	/* The application core owns the RTC power-on sequence: wait until
	 * the 32K domain is readable before registering, so that hctosys
	 * succeeds on the first try. On timeout, warn but do not block —
	 * read_time will keep returning -EINVAL if the xtal is bad.
	 */
	ret = readl_poll_timeout(chip->base + RTC_REG_TCNT, tcnt,
				tcnt != U32_MAX, 1000, 300000);
	if (ret)
		dev_warn(dev, "32K clk not ready within 300ms\n");

	aic_rtc_low_power(chip);
	platform_set_drvdata(pdev, chip);

	chip->rtc_dev->ops = &aic_rtc_ops;
	/* range is tied to DTS start-year: range_min == start_secs makes
	 * the core's offset_secs = 0, fully bypassing the start-year
	 * windowing/folding mechanism (no double mapping).
	 */
	chip->rtc_dev->range_min = chip->epoch_secs;
	chip->rtc_dev->range_max = chip->epoch_secs + (timeu64_t)U32_MAX;

	/* Keep wakeup-capable even without wakeup-source, so userspace can
	 * enable alarm wakeup via sysfs at runtime.
	 */
	device_set_wakeup_capable(dev, 1);
	ret = devm_rtc_register_device(chip->rtc_dev);
	if (ret) {
		dev_err(dev, "Failed to register RTC device\n");
		return ret;
	}

#ifndef CONFIG_RTC_DRV_ARTINCHIP_V20
	if (chip->use_xtal) {
		INIT_WORK(&chip->det_work, aic_rtc_det_work_fn);
		ret = devm_add_action_or_reset(dev, aic_rtc_cancel_det_work,
				chip);
		if (ret)
			return ret;
		schedule_work(&chip->det_work);
	}
#endif
	dev_info(dev, "ArtInChip RTC loaded\n");
	return 0;
}

static int __maybe_unused aic_rtc_suspend(struct device *dev)
{
	/* process some voltage configuration if needed */
	return 0;
}

static int __maybe_unused aic_rtc_resume(struct device *dev)
{
	/* process some voltage configuration if needed */
	return 0;
}

static SIMPLE_DEV_PM_OPS(aic_rtc_pm_ops, aic_rtc_suspend, aic_rtc_resume);

static const struct of_device_id aic_rtc_match[] = {
	{ .compatible = "artinchip,aic-rtc-v2.0" },
	{ .compatible = "artinchip,aic-rtc-v2.1" },
	{ .compatible = "artinchip,aic-rtc-v2.2" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, aic_rtc_match);

static struct platform_driver aic_rtc_driver = {
	.probe		= aic_rtc_probe,
	.driver		= {
		.name		= AIC_RTC_NAME,
		.of_match_table = aic_rtc_match,
		.pm = &aic_rtc_pm_ops,
	},
};

module_platform_driver(aic_rtc_driver);
