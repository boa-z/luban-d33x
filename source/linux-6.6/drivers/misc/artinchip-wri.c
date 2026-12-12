// SPDX-License-Identifier: GPL-2.0-only
/*
 * Warm Reset Info driver of ArtInChip SoC
 *
 * Copyright (C) 2020-2026 ArtInChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 *           Li Siyao <siyao.li@artinchip.com>
 */
#include <linux/errno.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/platform_device.h>
#include <linux/of_platform.h>
#include <linux/module.h>
#include <linux/reboot-reason.h>
#include <linux/nvmem-provider.h>

#define AIC_WRI_NAME			"aic-wri"

/* Register definition for RTC */
#define RTC_REBOOT_REASON_MASK		GENMASK(7, 4)
#define RTC_REBOOT_REASON_SHIFT		4
#define RTC_WR_EN_KEY			0xAC
#define RTC_REG_SYSBAK			0x100
#define RTC_REG_SYSBAK_OFFSET		0x4
#define WRI_RTC_WRITE_ENABLE(base)	writeb(RTC_WR_EN_KEY, base)
#define WRI_RTC_WRITE_DISABLE(base)	writeb(0, base)
#define WRI_RTC_WRITEB(val, reg, base) \
	do { \
		WRI_RTC_WRITE_ENABLE(base); \
		writeb((val) & 0xFF, (base) + (reg)); \
		WRI_RTC_WRITE_DISABLE(base); \
	} while (0)

/* Register definition for WRI */
#define WRI_RST_FLAG			0x000
#define WRI_VER				0xFFC
#define WRI_FLAG_SE_DM_NDM_RST		BIT(30)
#define WRI_FLAG_SE_WDOG_CPU_RST	BIT(29)
#define WRI_FLAG_SE_WDOG_SYS_RST	BIT(28)
#define WRI_FLAG_SC_DM_CPU_RST		BIT(27)
#define WRI_FLAG_SC_DM_NDM_RST		BIT(26)
#define WRI_FLAG_SC_WDOG_CPU_RST	BIT(25)
#define WRI_FLAG_SC_WDOG_SYS_RST	BIT(24)
#define WRI_FLAG_CS_DM_CPU_RST		BIT(23)
#define WRI_FLAG_CS_DM_NDM_RST		BIT(22)
#define WRI_FLAG_CS_WDOG_CPU_RST	BIT(21)
#define WRI_FLAG_CS_WDOG_SYS_RST	BIT(20)
#define WRI_FLAG_SP_DM_CPU_RST		BIT(19)
#define WRI_FLAG_SP_DM_NDM_RST		BIT(18)
#define WRI_FLAG_SP_WDOG_CPU_RST	BIT(17)
#define WRI_FLAG_SP_WDOG_SYS_RST	BIT(16)
#define WRI_FLAG_THS_RST		BIT(9)
#define WRI_FLAG_PIN_RST		BIT(8)
#define WRI_FLAG_RTC_POR		BIT(3)
#define WRI_FLAG_VDD11_C908_POR		BIT(2)
#define WRI_FLAG_VDD11_SW_POR		BIT(1)
#define WRI_FLAG_VDD11_SP_POR		BIT(0)

struct aic_wri_dev {
	struct attribute_group attrs;
	struct platform_device *pdev;
	struct device *dev;
	void __iomem *regs;
};

enum aic_warm_reset_type {
	WRI_TYPE_VDD11_SP_POR = 0,
	WRI_TYPE_VDD11_SW_POR,
	WRI_TYPE_VDD11_C908_POR,
	WRI_TYPE_RTC_POR,
	WRI_TYPE_PIN_RST,
	WRI_TYPE_THS_RST,
	WRI_TYPE_SP_WDOG_SYS_RST,
	WRI_TYPE_SP_WDOG_CPU_RST,
	WRI_TYPE_SP_DM_NDM_RST,
	WRI_TYPE_SP_DM_CPU_RST,
	WRI_TYPE_CS_WDOG_SYS_RST,
	WRI_TYPE_CS_WDOG_CPU_RST,
	WRI_TYPE_CS_DM_NDM_RST,
	WRI_TYPE_CS_DM_CPU_RST,
	WRI_TYPE_SC_WDOG_SYS_RST,
	WRI_TYPE_SC_WDOG_CPU_RST,
	WRI_TYPE_SC_DM_NDM_RST,
	WRI_TYPE_SC_DM_CPU_RST,
	WRI_TYPE_SE_WDOG_SYS_RST,
	WRI_TYPE_SE_WDOG_CPU_RST,
	WRI_TYPE_SE_DM_NDM_RST,

	WRI_TYPE_MAX
};

struct reboot_info {
	u32 inited;
	u32 reg_val;
	enum aic_reboot_reason sw_reason;
	enum aic_warm_reset_type hw_reason;
};

static struct reboot_info g_last_reboot = {0};
static void __iomem *g_rtc_wr_base;
static enum aic_reboot_reason g_prev_reason = REBOOT_REASON_INVALID;

static char *sw_reasons[] = {"Cold Reboot", "CS CMD Reboot", "SC CMD Reboot",
			     "SP CMD Reboot", "SE CMD Reboot", "CMD Shutdown",
			     "Suspend", "Upgrade", "", "",
			     "SW Lockup", "Hw Lockup", "Panic", "",
			     "", ""};

static DEFINE_MUTEX(user_lock);

static void aic_set_sw_reset_reason(enum aic_reboot_reason r)
{
	u32 cur = 0;

	if (!g_rtc_wr_base)
		return;

	mutex_lock(&user_lock);
	cur = readb(g_rtc_wr_base + RTC_REG_SYSBAK_OFFSET);

	if (cur >> RTC_REBOOT_REASON_SHIFT) {
		mutex_unlock(&user_lock);
		return;
	}

	cur |= (r << RTC_REBOOT_REASON_SHIFT) & RTC_REBOOT_REASON_MASK;
	WRI_RTC_WRITEB(cur, RTC_REG_SYSBAK_OFFSET, g_rtc_wr_base);
	mutex_unlock(&user_lock);

	if (likely(r < ARRAY_SIZE(sw_reasons)))
		pr_info("Set SW reboot reason: [%d] %s\n", r, sw_reasons[r]);
	else
		pr_info("Invalid SW reset reason: %d\n", r);
}

enum aic_reboot_reason aic_get_sw_reset_reason(void)
{
	u32 cur = 0;

	if (!g_rtc_wr_base)
		return REBOOT_REASON_INVALID;

	if (g_prev_reason == REBOOT_REASON_INVALID) {
		mutex_lock(&user_lock);
		cur = readb(g_rtc_wr_base + RTC_REG_SYSBAK_OFFSET);
		g_prev_reason = cur >> RTC_REBOOT_REASON_SHIFT;
		cur &= ~RTC_REBOOT_REASON_MASK;

		WRI_RTC_WRITEB(cur, RTC_REG_SYSBAK_OFFSET, g_rtc_wr_base);
		mutex_unlock(&user_lock);
	}
	if (likely(g_prev_reason < ARRAY_SIZE(sw_reasons)))
		pr_info("The software reset reason: [%d] %s\n", g_prev_reason,
			sw_reasons[g_prev_reason]);
	else
		pr_info("Invalid software reset reason: %#x\n", g_prev_reason);

	return g_prev_reason;
}

void aic_set_reboot_reason(enum aic_reboot_reason r)
{
	aic_set_sw_reset_reason(r);
}
EXPORT_SYMBOL_GPL(aic_set_reboot_reason);

static ssize_t aicupg_store(struct device *dev,
			    struct device_attribute *devattr,
			    const char *buf, size_t count)
{
	if (strlen(buf) != 2 || strncmp(buf, "1", 1))
		dev_info(dev, "Invalid argument: %s\n", buf);
	else
		aic_set_sw_reset_reason(REBOOT_REASON_UPGRADE);
	return count;
}
static DEVICE_ATTR_WO(aicupg);

#define RTC_REBOOT_DEVICE_PTUPG_USB	0x8
#define RTC_REBOOT_DEVICE_PTUPG_UART	0x9
#define RTC_REBOOT_DEVICE_AICUPG_USB	0xA
#define RTC_REBOOT_DEVICE_AICUPG_UART	0xB
#define RTC_REBOOT_REASON_UPG		(4)

static void aic_set_sw_reboot_device(int r)
{
	u32 cur = 0;

	if (!g_rtc_wr_base)
		return;

	mutex_lock(&user_lock);
	cur = r | (RTC_REBOOT_REASON_UPG << RTC_REBOOT_REASON_SHIFT);
	WRI_RTC_WRITEB(cur, RTC_REG_SYSBAK_OFFSET, g_rtc_wr_base);
	mutex_unlock(&user_lock);
	cur = readb(g_rtc_wr_base + RTC_REG_SYSBAK_OFFSET);
}

static ssize_t boot_rom_store(struct device *dev,
			    struct device_attribute *devattr,
			    const char *buf, size_t count)
{
	if (!strncmp(buf, "ptusb", 5))
		aic_set_sw_reboot_device(RTC_REBOOT_DEVICE_PTUPG_USB);
	else if (!strncmp(buf, "ptuart", 6))
		aic_set_sw_reboot_device(RTC_REBOOT_DEVICE_PTUPG_UART);
	else if (!strncmp(buf, "aicusb", 6))
		aic_set_sw_reboot_device(RTC_REBOOT_DEVICE_AICUPG_USB);
	else if (!strncmp(buf, "aicuart", 7))
		aic_set_sw_reboot_device(RTC_REBOOT_DEVICE_AICUPG_UART);
	else
		aic_set_sw_reboot_device(RTC_REBOOT_DEVICE_AICUPG_USB);

	return count;
}
static DEVICE_ATTR_WO(boot_rom);

static int aic_rtc_nvmem_write(void *priv, unsigned int offset, void *val,
			       size_t bytes)
{
	int i;
	u32 *pval = (u32 *)val;

	pr_debug("%s() write %ld byte, offset %d\n", __func__, bytes, offset);
	mutex_lock(&user_lock);
	for (i = 0; i < (bytes + 3) / 4; i++, pval++) {
		WRI_RTC_WRITEB(*pval, RTC_REG_SYSBAK_OFFSET + offset + i * 4, g_rtc_wr_base);
		pr_debug("%s() SYS_BAK reg %#x: %#x\n", __func__,
			 RTC_REG_SYSBAK_OFFSET + offset + i * 4, *pval);
	}
	mutex_unlock(&user_lock);

	return 0;
}

static int aic_rtc_nvmem_read(void *priv, unsigned int offset,
			      void *val, size_t bytes)
{
	int i;
	u32 *pval = (u32 *)val;

	pr_debug("%s() read %ld byte, offset %d\n", __func__, bytes, offset);
	mutex_lock(&user_lock);
	for (i = 0; i < (bytes + 3) / 4; i++, pval++) {
		*pval = readb(g_rtc_wr_base + RTC_REG_SYSBAK_OFFSET + offset + i * 4);
		pr_debug("%s() SYS_BAK reg %#x: %#x\n", __func__,
			 RTC_REG_SYSBAK_OFFSET + offset + i * 4, *pval);
	}
	mutex_unlock(&user_lock);

	return 0;
}

enum aic_warm_reset_type aic_hw_type_get(void __iomem *regs)
{
	u32 val = 0;
	s8 i;
	u32 wr_bit[WRI_TYPE_MAX] = {WRI_FLAG_VDD11_SP_POR,
				    WRI_FLAG_VDD11_SW_POR,
				    WRI_FLAG_VDD11_C908_POR,
				    WRI_FLAG_RTC_POR,
				    WRI_FLAG_PIN_RST,
				    WRI_FLAG_THS_RST,
				    WRI_FLAG_SP_WDOG_SYS_RST,
				    WRI_FLAG_SP_WDOG_CPU_RST,
				    WRI_FLAG_SP_DM_NDM_RST,
				    WRI_FLAG_SP_DM_CPU_RST,
				    WRI_FLAG_CS_WDOG_SYS_RST,
				    WRI_FLAG_CS_WDOG_CPU_RST,
				    WRI_FLAG_CS_DM_NDM_RST,
				    WRI_FLAG_CS_DM_CPU_RST,
				    WRI_FLAG_SC_WDOG_SYS_RST,
				    WRI_FLAG_SC_WDOG_CPU_RST,
				    WRI_FLAG_SC_DM_NDM_RST,
				    WRI_FLAG_SC_DM_CPU_RST,
				    WRI_FLAG_SE_WDOG_SYS_RST,
				    WRI_FLAG_SE_WDOG_CPU_RST,
				    WRI_FLAG_SE_DM_NDM_RST
				    };

	val = readl(regs + WRI_RST_FLAG);
	if (!val)
		return WRI_TYPE_VDD11_SP_POR;

	g_last_reboot.reg_val = val;
	writel(val, regs + WRI_RST_FLAG);
	for (i = WRI_TYPE_MAX - 1; i >= 0; i--) {
		if (val & wr_bit[i]) {
			g_last_reboot.hw_reason = (enum aic_warm_reset_type)i;
			return g_last_reboot.hw_reason;
		}
	}

	pr_warn("Invalid warm reset flag: %#x\n", val);
	return WRI_TYPE_VDD11_SP_POR;
}

enum aic_reboot_reason aic_sw_type_get(void)
{
	g_last_reboot.sw_reason = aic_get_sw_reset_reason();
	return g_last_reboot.sw_reason;
}

static void aic_wri_status_load(void __iomem *regs)
{
	aic_hw_type_get(regs);
	aic_sw_type_get();
	g_last_reboot.inited = true;
}

static enum aic_reboot_reason aic_judge_reset_reason(enum aic_warm_reset_type hw,
						     enum aic_reboot_reason sw)
{
	enum aic_reboot_reason r = (enum aic_reboot_reason)sw;

	/* First, check the software-triggered reset */
	if (hw == WRI_TYPE_SP_WDOG_SYS_RST || hw == WRI_TYPE_SP_WDOG_CPU_RST || hw == WRI_TYPE_CS_WDOG_SYS_RST || hw == WRI_TYPE_CS_WDOG_CPU_RST || hw == WRI_TYPE_SC_WDOG_SYS_RST || hw == WRI_TYPE_SC_WDOG_CPU_RST || hw == WRI_TYPE_SE_WDOG_SYS_RST || hw == WRI_TYPE_SE_WDOG_CPU_RST) {
		switch (hw) {
		case WRI_TYPE_SP_WDOG_SYS_RST:
			pr_info("Reset action: SPSS Watchdog-system-Reset\n");
			break;
		case WRI_TYPE_SP_WDOG_CPU_RST:
			pr_info("Reset action: SPSS Watchdog-CPU-Reset\n");
			break;
		case WRI_TYPE_CS_WDOG_SYS_RST:
			pr_info("Reset action: CSYS Watchdog-system-Reset\n");
			break;
		case WRI_TYPE_CS_WDOG_CPU_RST:
			pr_info("Reset action: CSYS Watchdog-CPU-Reset\n");
			break;
		case WRI_TYPE_SC_WDOG_SYS_RST:
			pr_info("Reset action: SCSS Watchdog-system-Reset\n");
			break;
		case WRI_TYPE_SC_WDOG_CPU_RST:
			pr_info("Reset action: SCSS Watchdog-CPU-Reset\n");
			break;
		case WRI_TYPE_SE_WDOG_SYS_RST:
			pr_info("Reset action: SESS Watchdog-system-Reset\n");
			break;
		case WRI_TYPE_SE_WDOG_CPU_RST:
			pr_info("Reset action: SESS Watchdog-CPU-Reset\n");
			break;
		default:
			pr_info("Reset action: Unknown(%d)\n", hw);
			break;
		}

		pr_info("Reset reason: %s\n", sw_reasons[sw]);
#if 0
		switch (sw) {
		case REBOOT_REASON_UPGRADE:
			pr_info("Reset reason: Upgrade-Mode\n");
			break;
		case REBOOT_REASON_SW_LOCKUP:
			pr_info("Reset reason: Software-Lockup\n");
			break;
		case REBOOT_REASON_HW_LOCKUP:
			pr_info("Reset reason: Hardware-Lockup\n");
			break;
		case REBOOT_REASON_PANIC:
			pr_info("Reset reason: Kernel-Panic\n");
			break;
		case REBOOT_REASON_CS_CMD_REBOOT:
			pr_info("Reset reason: CSYS Command-Reboot\n");
			break;
		case REBOOT_REASON_SC_CMD_REBOOT:
			pr_info("Reset reason: SCSS Command-Reboot\n");
			break;
		case REBOOT_REASON_SP_CMD_REBOOT:
			pr_info("Reset reason: SPSS Command-Reboot\n");
			break;
		case REBOOT_REASON_SE_CMD_REBOOT:
			pr_info("Reset reason: SESS Command-Reboot\n");
			break;
		case REBOOT_REASON_RAMDUMP:
			pr_info("Ramdump\n");
			break;
		default:
			pr_info("Unknown(%d)\n", r);
			break;
		}
#endif
		return r;
	}

	if (r == REBOOT_REASON_CMD_SHUTDOWN) {
		pr_info("Reset reason: Command-Poweroff\n");
		return r;
		}

	if (r == REBOOT_REASON_SUSPEND) {
		pr_info("Reset reason: Suspend\n");
		return r;
	}

	/* Second, check the hardware-triggered reset */
	if (r == REBOOT_REASON_COLD) {
		if (hw == WRI_TYPE_VDD11_SP_POR) {
			pr_info("Startup reason: SP Power-On-Reset\n");
			return (enum aic_reboot_reason)sw;
		}

		if (hw == WRI_TYPE_VDD11_SW_POR) {
			pr_info("Startup reason: SW Power-On-Reset\n");
			return (enum aic_reboot_reason)sw;
		}

		if (hw == WRI_TYPE_VDD11_C908_POR) {
			pr_info("Startup reason: C908 Power-On-Reset\n");
			return (enum aic_reboot_reason)sw;
		}

		pr_info("Reset action: Warm-Reset");
		switch (hw) {
		case WRI_TYPE_RTC_POR:
			pr_info("Reset reason: RTC-Power-Down\n");
			r = REBOOT_REASON_RTC_POR;
			break;
		case WRI_TYPE_PIN_RST:
			pr_info("Reset reason: Extend-Reset\n");
			r = REBOOT_REASON_PIN_RST;
			break;
		case WRI_TYPE_THS_RST:
			pr_info("Reset reason: OTP-Reset\n");
			r = REBOOT_REASON_THS_RST;
			break;
		case WRI_TYPE_SP_DM_NDM_RST:
			pr_info("Reset reason: SPSS NDM Reset\n");
			r = REBOOT_REASON_SP_DM_NDM_RST;
			break;
		case WRI_TYPE_SP_DM_CPU_RST:
			pr_info("Reset reason: SPSS DM CPU Reset\n");
			r = REBOOT_REASON_SP_DM_CPU_RST;
			break;
		case WRI_TYPE_CS_DM_NDM_RST:
			pr_info("Reset reason: CSYS NDM Reset\n");
			r = REBOOT_REASON_CS_DM_NDM_RST;
			break;
		case WRI_TYPE_CS_DM_CPU_RST:
			pr_info("Reset reason: CSYS DM CPU Reset\n");
			r = REBOOT_REASON_CS_DM_CPU_RST;
			break;
		case WRI_TYPE_SC_DM_NDM_RST:
			pr_info("Reset reason: SCSS NDM Reset\n");
			r = REBOOT_REASON_SC_DM_NDM_RST;
			break;
		case WRI_TYPE_SC_DM_CPU_RST:
			pr_info("Reset reason: SCSS DM CPU Reset\n");
			r = REBOOT_REASON_SC_DM_CPU_RST;
			break;
		case WRI_TYPE_SE_DM_NDM_RST:
			pr_info("Reset reason: SESS NDM Reset\n");
			r = REBOOT_REASON_SE_DM_NDM_RST;
			break;
		default:
			pr_info("Unknown(%d)\n", hw);
			break;
		}
		return r;
	}

	pr_warn("Unknown reset reason: %d - %d\n", hw, sw);
	return r;
}

static ssize_t hw_reset_reason_show(struct device *dev,
				    struct device_attribute *devattr, char *buf)
{
	struct aic_wri_dev *wri = dev_get_drvdata(dev);
	int ver = readl(wri->regs + WRI_VER);
	u32 reg_val = 0;

	if (!g_last_reboot.inited)
		aic_wri_status_load(wri->regs);

	reg_val = g_last_reboot.reg_val;
	return sprintf(buf, "In WRI V%d.%d%d, the last reset is %#x\n"
		       "[Global!]: Ext: %s OTP: %s\n"
		       "           POR: RTC %s C908 %s SW %s SP %s\n"
		       "[Sub Sys]:\n"
		       "========================\n"
		       "     Watchdog    DM NDM!\n"
		       "---- --------- ---- ----\n"
		       "CSYS %3s | %-3s %4s %4s\n"
		       "SPSS %3s | %-3s %4s %4s\n"
		       "SCSS %3s | %-3s %4s %4s\n"
		       "SESS %3s | %-3s %4s %4s\n"
		       "========================\n",
		       ver >> 8, (ver >> 4) & 0xF, ver & 0xF, reg_val,
		       /* Global system */
		       reg_val & WRI_FLAG_PIN_RST ? "R" : ".",
		       reg_val & WRI_FLAG_THS_RST ? "R" : ".",
		       reg_val & WRI_FLAG_RTC_POR ? "R" : ".",
		       reg_val & WRI_FLAG_VDD11_C908_POR ? "R" : ".",
		       reg_val & WRI_FLAG_VDD11_SW_POR ? "R" : ".",
		       reg_val & WRI_FLAG_VDD11_SP_POR ? "R" : ".",
		       /* CSYS */
		       reg_val & WRI_FLAG_CS_WDOG_CPU_RST ? "CPU" : ".",
		       reg_val & WRI_FLAG_CS_WDOG_SYS_RST ? "SYS" : ".",
		       reg_val & WRI_FLAG_CS_DM_CPU_RST ? "R" : ".",
		       reg_val & WRI_FLAG_CS_DM_NDM_RST ? "R" : ".",
		       /* SPSS */
		       reg_val & WRI_FLAG_SP_WDOG_CPU_RST ? "CPU" : ".",
		       reg_val & WRI_FLAG_SP_WDOG_SYS_RST ? "SYS" : ".",
		       reg_val & WRI_FLAG_SP_DM_CPU_RST ? "R" : ".",
		       reg_val & WRI_FLAG_SP_DM_NDM_RST ? "R" : ".",
		       /* SCSS */
		       reg_val & WRI_FLAG_SC_WDOG_CPU_RST ? "CPU" : ".",
		       reg_val & WRI_FLAG_SC_WDOG_SYS_RST ? "SYS" : ".",
		       reg_val & WRI_FLAG_SC_DM_CPU_RST ? "R" : ".",
		       reg_val & WRI_FLAG_SC_DM_NDM_RST ? "R" : ".",
		       /* SESS */
		       reg_val & WRI_FLAG_SE_WDOG_CPU_RST ? "CPU" : ".",
		       reg_val & WRI_FLAG_SE_WDOG_SYS_RST ? "SYS" : ".", "-",
		       reg_val & WRI_FLAG_SE_DM_NDM_RST ? "R" : ".");
}
static DEVICE_ATTR_RO(hw_reset_reason);

static ssize_t reboot_reason_show(struct device *dev,
				  struct device_attribute *devattr,
				  char *buf)
{
	struct aic_wri_dev *wri = dev_get_drvdata(dev);
	void __iomem *regs = wri->regs;
	enum aic_warm_reset_type hw;
	enum aic_reboot_reason sw;

	if (g_last_reboot.inited)
		return sprintf(buf, "%d\n",
			       aic_judge_reset_reason(g_last_reboot.hw_reason,
						      g_last_reboot.sw_reason));
	hw = aic_hw_type_get(regs);
	sw = aic_sw_type_get();
	if (!sw)
		sw = REBOOT_REASON_COLD;
	g_last_reboot.inited = 1;
	return sprintf(buf, "%d\n", aic_judge_reset_reason(hw, sw));
}
static DEVICE_ATTR_RO(reboot_reason);

static ssize_t sw_reset_reason_show(struct device *dev,
				    struct device_attribute *devattr,
				    char *buf)
{
	return sprintf(buf, "%d\n", aic_get_sw_reset_reason());
}
static DEVICE_ATTR_RO(sw_reset_reason);

static struct attribute *aic_wri_attr[] = {
	&dev_attr_reboot_reason.attr,
	&dev_attr_sw_reset_reason.attr,
	&dev_attr_hw_reset_reason.attr,
	&dev_attr_aicupg.attr,
	&dev_attr_boot_rom.attr,
	NULL
};

static int aic_wri_probe(struct platform_device *pdev)
{
	struct aic_wri_dev *wri;
	int ret = 0;
	struct device *dev = &pdev->dev;
	struct nvmem_config *nvmem_cfg;
	struct nvmem_device *nvmem;

	wri = devm_kzalloc(&pdev->dev, sizeof(struct aic_wri_dev),
			   GFP_KERNEL);
	if (!wri)
		return -ENOMEM;

	wri->pdev = pdev;

	wri->regs = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(wri->regs))
		return PTR_ERR(wri->regs);

	g_rtc_wr_base = devm_platform_ioremap_resource(pdev, 1);
	if (IS_ERR(g_rtc_wr_base))
		return PTR_ERR(g_rtc_wr_base);

	wri->attrs.attrs = aic_wri_attr;
	ret = sysfs_create_group(&pdev->dev.kobj, &wri->attrs);
	if (ret)
		return ret;

	nvmem_cfg = devm_kzalloc(dev, sizeof(*nvmem_cfg), GFP_KERNEL);
	if (!nvmem_cfg)
		return -ENOMEM;

	nvmem_cfg->dev = dev;
	nvmem_cfg->name = "rtc_nvram";
	nvmem_cfg->size = 64;
	nvmem_cfg->word_size = 4;
	nvmem_cfg->stride = 4;
	nvmem_cfg->priv = wri;
	nvmem_cfg->type = NVMEM_TYPE_BATTERY_BACKED;
	nvmem_cfg->reg_read = aic_rtc_nvmem_read;
	nvmem_cfg->reg_write = aic_rtc_nvmem_write;
	nvmem = devm_nvmem_register(dev, nvmem_cfg);
	if (IS_ERR(nvmem))
		return PTR_ERR(nvmem);

	aic_wri_status_load(wri->regs);
	platform_set_drvdata(pdev, wri);
	dev_info(&pdev->dev, "ArtInChip WRI Loaded\n");
	return PTR_ERR_OR_ZERO(nvmem);
};

static const struct of_device_id aic_wri_of_match[] = {
	{
		.compatible = "artinchip,aic-wri-v1.3",
	},
	{}
};
MODULE_DEVICE_TABLE(of, aic_wri_of_match);

static struct platform_driver aic_wri_driver = {
	.driver = {
		.name = AIC_WRI_NAME,
		.of_match_table = of_match_ptr(aic_wri_of_match),
	},
	.probe = aic_wri_probe,
};
module_platform_driver(aic_wri_driver);

MODULE_DESCRIPTION("Warm Reset Info driver of ArtInChip SoC");
MODULE_LICENSE("GPL");
