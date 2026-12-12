// SPDX-License-Identifier: GPL-2.0-only
/*
 * Warm Reset Info driver of ArtInChip SoC
 *
 * Copyright (C) 2020-2026 ArtInChip Technology Co., Ltd.
 * Authors:  Xu Weihui <weihui.xu@artinchip.com>
 */
#include <linux/errno.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/platform_device.h>
#include <linux/of_platform.h>
#include <linux/module.h>
#include <linux/reboot.h>
#include <linux/reboot-reason.h>
#include <linux/nvmem-provider.h>

#define AIC_WRI_NAME			"aic-wri"

/* Register definition for RTC */
#define SW_RESET_REASON_MASK		GENMASK(7, 4)
#define SW_RESET_REASON_SHIFT		4

#ifdef CONFIG_ARTINCHIP_WRI_V20
/* SYSBAK register belongs to RTC */
#define SYSBAK_REG_OFFSET		0x4 // relative to RTC_WR_KEY register
#define RTC_WR_EN_KEY			0xAC
#define RTC_WRITE_ENABLE(base)		writeb(RTC_WR_EN_KEY, base)
#define RTC_WRITE_DISABLE(base)		writeb(0, base)
#define WRI_RTC_WRITEB(val, reg, base) \
	do { \
		RTC_WRITE_ENABLE(base); \
		writeb((val) & 0xFF, (base) + (reg)); \
		RTC_WRITE_DISABLE(base); \
	} while (0)
#else
/* SYSBAK register belongs to WRI */
#define SYSBAK_REG_OFFSET		0x100
#endif

/* Register definition for WRI */
#define WRI_RST_FLAG			0x000
#define WRI_VER				0xFFC

#define WRI_FLAG_RTC_POR		BIT(31)
#define WRI_FLAG_PRCM_RST_AP_CPU	BIT(29)
#define WRI_FLAG_PRCM_RST_AP_SYS	BIT(28)
#define WRI_FLAG_THS_RST		BIT(11)
#define WRI_FLAG_AP_WDOG_RST		BIT(10)
#define WRI_FLAG_AP_DM_RST		BIT(9)
#define WRI_FLAG_EXT_PIN_RST		BIT(8)
#define WRI_FLAG_RT_WDOG_RST		BIT(6)
#define WRI_FLAG_RT_DM_RST		BIT(5)
#define WRI_FLAG_VCC33_BOR		BIT(3)
#define WRI_FLAG_VDD09_AP_CPU_POR	BIT(2)
#define WRI_FLAG_VDD09_AP_SYS_POR	BIT(1)
#define WRI_FLAG_VDD09_RT_SYS_POR	BIT(0)

struct aic_wri_dev {
	struct attribute_group attrs;
	struct platform_device *pdev;
	struct device *dev;
	void __iomem *regs;
};

struct aic_reset_info {
	bool inited;
	u32  reg_val;
	u32  hw_reason;
	enum aic_reboot_reason sw_reason;
};

struct flag_2_reason {
	u32  flag;
	enum aic_reboot_reason type;
	char desc[32];
};

static struct flag_2_reason g_wri_hw_reasons[] = {
/* Global */
{WRI_FLAG_EXT_PIN_RST, REBOOT_REASON_EXT_PIN_RST, "Extend PIN Reset"},
{WRI_FLAG_THS_RST,     REBOOT_REASON_THS_RST,     "OTP Reset"},
{WRI_FLAG_VCC33_BOR,   REBOOT_REASON_VCC33_BOR,   "VCC33 Brown-Out-Reset"},
/* RTSS */
{WRI_FLAG_VDD09_RT_SYS_POR, REBOOT_REASON_VDD09_RT_SYS_POR, "Cold Reboot"},
{WRI_FLAG_RT_DM_RST,        REBOOT_REASON_RT_DM_RST,        "RT JTAG Reset"},
{WRI_FLAG_RT_WDOG_RST,      REBOOT_REASON_RT_WDOG_RST,      "RT Watchdog Reset"},
{WRI_FLAG_RTC_POR,          REBOOT_REASON_RTC_POR,          "RTC Power-On-Reset"},
/* APSS */
{WRI_FLAG_AP_DM_RST,        REBOOT_REASON_AP_DM_RST,        "AP JTAG Reset"},
{WRI_FLAG_AP_WDOG_RST,      REBOOT_REASON_AP_WDOG_RST,      "AP Watchdog Reset"},
{WRI_FLAG_VDD09_AP_SYS_POR, REBOOT_REASON_VDD09_AP_SYS_POR, "APSS Power-On-Reset"},
{WRI_FLAG_VDD09_AP_CPU_POR, REBOOT_REASON_VDD09_AP_CPU_POR, "AP CPU Power-On-Reset"},
{WRI_FLAG_PRCM_RST_AP_SYS,  REBOOT_REASON_PRCM_RST_AP_SYS,  "PRCM reset AP SubSystem"},
{WRI_FLAG_PRCM_RST_AP_CPU,  REBOOT_REASON_PRCM_RST_AP_CPU,  "PRCM reset AP CPU"}
};

static struct aic_reset_info g_last_reboot = {0};
static void __iomem *g_sysbak_base;
static enum aic_reboot_reason g_prev_reason = REBOOT_REASON_INVALID;

static char *sw_reasons[] = {"Cold Reboot", "AP CMD-Reboot", "RT CMD-Reboot",
			     "CMD-Shutdown", "Upgrade", "Bootloader Upgrade",
			     "Suspend", "", "", "",
			     "SW-Lockup", "HW-Lockup", "Panic", "Ramdump",
			     "", ""};

static DEFINE_MUTEX(user_lock);

static u32 aic_read_reason_from_sysbak(void)
{
#ifdef CONFIG_ARTINCHIP_WRI_V20
	return readb(g_sysbak_base + SYSBAK_REG_OFFSET);
#else
	return readl(g_sysbak_base);
#endif
}

static void aic_write_reason_to_sysbak(u32 val)
{
#ifdef CONFIG_ARTINCHIP_WRI_V20
	WRI_RTC_WRITEB(val, SYSBAK_REG_OFFSET, g_sysbak_base);
#else
	writel(val, g_sysbak_base);
#endif
}

static void aic_clear_reason_to_sysbak(void)
{
	mutex_lock(&user_lock);
#ifdef CONFIG_ARTINCHIP_WRI_V20
	WRI_RTC_WRITEB(0, SYSBAK_REG_OFFSET, g_sysbak_base);
#else
	writel(0, g_sysbak_base);
#endif
	mutex_unlock(&user_lock);
}

static void aic_set_sw_reset_reason(enum aic_reboot_reason r)
{
	u32 cur = 0;

	if (!g_sysbak_base)
		return;

	mutex_lock(&user_lock);

	cur = aic_read_reason_from_sysbak();

	/* Ignore 'r' if someone had set one valid reason.
	 * Such as aicupg case, this API will called twice:
	 * REBOOT_REASON_UPGRADE and CMD_REBOOT(need be ignored)
	 */
	if ((cur & SW_RESET_REASON_MASK) >> SW_RESET_REASON_SHIFT) {
		mutex_unlock(&user_lock);
		return;
	}

	cur |= (r << SW_RESET_REASON_SHIFT) & SW_RESET_REASON_MASK;
	aic_write_reason_to_sysbak(cur);

	mutex_unlock(&user_lock);

	if (likely(r < ARRAY_SIZE(sw_reasons)))
		pr_info("Set SW reset reason: [%d] %s\n", r, sw_reasons[r]);
	else
		pr_info("Invalid SW reset reason: %d\n", r);
}

static enum aic_reboot_reason aic_get_sw_reset_reason(void)
{
	u32 cur = 0;

	if (!g_sysbak_base)
		return REBOOT_REASON_INVALID;

	if (g_prev_reason == REBOOT_REASON_INVALID) {
		mutex_lock(&user_lock);

		cur = aic_read_reason_from_sysbak();
		g_prev_reason = (cur & SW_RESET_REASON_MASK) >> SW_RESET_REASON_SHIFT;

		/* Clear it */
		cur &= ~SW_RESET_REASON_MASK;
		aic_write_reason_to_sysbak(cur);

		mutex_unlock(&user_lock);
	}
	if (likely(g_prev_reason < ARRAY_SIZE(sw_reasons)))
		pr_info("The software reset reason: [%d] %s\n",
			g_prev_reason, sw_reasons[g_prev_reason]);
	else
		pr_info("Invalid software reset reason: %#x\n", g_prev_reason);

	return g_prev_reason;
}

void aic_set_reboot_reason(enum aic_reboot_reason r)
{
	aic_set_sw_reset_reason(r);
}
EXPORT_SYMBOL_GPL(aic_set_reboot_reason);

static int aic_sysbak_nvmem_write(void *priv, unsigned int offset, void *val,
				  size_t bytes)
{
	int i;

	pr_debug("%s() write %ld byte, offset %#x\n", __func__, bytes, offset);
	mutex_lock(&user_lock);

#ifdef CONFIG_ARTINCHIP_WRI_V20
	u8 *pval = (u8 *)val;

	for (i = 0; i < bytes; i++, pval++) {
		WRI_RTC_WRITEB(*pval, SYSBAK_REG_OFFSET + (offset + i) * 4, g_sysbak_base);
		pr_debug("\t%#x: %#x\n", (offset + i) * 4, *pval);
	}
#else
	u32 *pval = (u32 *)val;

	for (i = 0; i < bytes / 4; i++, pval++) {
		writel(*pval, g_sysbak_base + (offset + i) * 4);
		pr_debug("\t%#x: %#x\n", (offset + i) * 4, *pval);
	}
#endif

	mutex_unlock(&user_lock);
	return 0;
}

static int aic_sysbak_nvmem_read(void *priv, unsigned int offset,
				 void *val, size_t bytes)
{
	int i;

	pr_debug("%s() read %ld byte, offset %#x\n", __func__, bytes, offset);
	mutex_lock(&user_lock);

#ifdef CONFIG_ARTINCHIP_WRI_V20
	u8 *pval = (u8 *)val;

	for (i = 0; i < bytes; i++, pval++) {
		*pval = readb(g_sysbak_base + SYSBAK_REG_OFFSET + (offset + i) * 4);
		pr_debug("\t%#x: %#x\n", (offset + i) * 4, *pval);
	}
#else
	u32 *pval = (u32 *)val;

	for (i = 0; i < bytes / 4; i++, pval++) {
		*pval = readl(g_sysbak_base + (offset + i) * 4);
		pr_debug("\t%#x: %#x\n", (offset + i) * 4, *pval);
	}
#endif

	mutex_unlock(&user_lock);
	return 0;
}

u32 aic_hw_type_get(void __iomem *regs)
{
	u32 val = 0;
	s8 i;

	val = readl(regs + WRI_RST_FLAG);
	if (!val) {
		pr_warn("WRI status is empty!\n");
		return 0;
	}

	g_last_reboot.reg_val = val;
	pr_debug("Reset flag: 0x%x\n", val);
	/* Clear it */
	writel(val, regs + WRI_RST_FLAG);

	for (i = 0; i < ARRAY_SIZE(g_wri_hw_reasons); i++) {
		if (val & g_wri_hw_reasons[i].flag) {
			g_last_reboot.hw_reason = g_wri_hw_reasons[i].type;
			return g_last_reboot.hw_reason;
		}
	}

	pr_warn("Invalid warm reset flag: %#x\n", val);
	return 0;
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

static enum aic_reboot_reason aic_judge_reset_reason(u32 hw,
						     enum aic_reboot_reason sw)
{
	enum aic_reboot_reason r = (enum aic_reboot_reason)sw;
	int i;

	/* First, check the software-triggered reboot */
	if (hw == REBOOT_REASON_AP_WDOG_RST) {
		pr_info("Reset action: AP Watchdog Reset\n");
		pr_info("Reset reason: [%d] %s\n", sw, sw_reasons[sw]);
		return sw;
	}

	if (r == REBOOT_REASON_CMD_SHUTDOWN) {
		pr_info("Reset reason: Command-Poweroff\n");
		return r;
	}

	if (r == REBOOT_REASON_SUSPEND) {
		pr_info("Reset reason: Suspend\n");
		return r;
	}

	/* Second, check the hardware-triggered reboot */
	if (r == REBOOT_REASON_COLD) {
		pr_info("Reset action: Warm-Reset");
		for (i = 0; i < ARRAY_SIZE(g_wri_hw_reasons); i++) {
			if (hw != g_wri_hw_reasons[i].type)
				continue;

			pr_info("Reset reason: [%d] %s\n",
				g_wri_hw_reasons[i].type,
				g_wri_hw_reasons[i].desc);
			return g_wri_hw_reasons[i].type;
		}

	}

	pr_warn("Unknown reboot reason: %d - %d\n", hw, sw);
	return 0;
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
		       "[Global!]: Ext: %s OTP: %s BOR: %s\n"
		       "[Sub Sys]:\n"
		       "========================================\n"
		       "      POR       PRCM Rst  Watchdog JTAG!\n"
		       "----- --------- --------- -------- -----\n"
		       "RTSS! %3s | %-3s     -     %8s %4s\n"
		       "APSS  %3s | %-3s %3s | %-3s %8s %4s\n"
		       "========================================\n",
		       ver >> 8, (ver >> 4) & 0xF, ver & 0xF, reg_val,
		       /* Global system */
		       reg_val & WRI_FLAG_EXT_PIN_RST ? "R" : ".",
		       reg_val & WRI_FLAG_THS_RST ? "R" : ".",
		       reg_val & WRI_FLAG_VCC33_BOR ? "R" : ".",
		       /* RTSS */
		       reg_val & WRI_FLAG_RTC_POR ? "RTC" : ".",
		       reg_val & WRI_FLAG_VDD09_RT_SYS_POR ? "SYS" : ".",
		       reg_val & WRI_FLAG_RT_WDOG_RST ? "R" : ".",
		       reg_val & WRI_FLAG_RT_DM_RST ? "R" : ".",
		       /* APSS */
		       reg_val & WRI_FLAG_VDD09_AP_CPU_POR ? "CPU" : ".",
		       reg_val & WRI_FLAG_VDD09_AP_SYS_POR ? "SYS" : ".",
		       reg_val & WRI_FLAG_PRCM_RST_AP_CPU ? "CPU" : ".",
		       reg_val & WRI_FLAG_PRCM_RST_AP_SYS ? "SYS" : ".",
		       reg_val & WRI_FLAG_AP_WDOG_RST ? "R" : ".",
		       reg_val & WRI_FLAG_AP_DM_RST ? "R" : ".");
}
static DEVICE_ATTR_RO(hw_reset_reason);

static ssize_t reboot_reason_show(struct device *dev,
				  struct device_attribute *devattr,
				  char *buf)
{
	struct aic_wri_dev *wri = dev_get_drvdata(dev);
	enum aic_reboot_reason r;

	if (!g_last_reboot.inited)
		aic_wri_status_load(wri->regs);

	r = aic_judge_reset_reason(g_last_reboot.hw_reason,
				   g_last_reboot.sw_reason);
	return sprintf(buf, "%d\n", r);
}
static DEVICE_ATTR_RO(reboot_reason);

static ssize_t sw_reset_reason_show(struct device *dev,
				    struct device_attribute *devattr,
				    char *buf)
{
	return sprintf(buf, "%d\n", aic_get_sw_reset_reason());
}
static DEVICE_ATTR_RO(sw_reset_reason);

static ssize_t aicupg_store(struct device *dev,
			    struct device_attribute *devattr,
			    const char *buf, size_t count)
{
	if (strlen(buf) == 2 && !strncmp(buf, "1", 1)) {
		/* Goto BROM upgmode */
		aic_clear_reason_to_sysbak();
		aic_set_sw_reset_reason(REBOOT_REASON_UPGRADE);
	} else if (strlen(buf) == 2 && !strncmp(buf, "2", 1)) {
		/* Goto U-Boot upgmode */
		aic_clear_reason_to_sysbak();
		aic_set_sw_reset_reason(REBOOT_REASON_BL_UPGRADE);
	} else {
		dev_info(dev, "Invalid argument: %s\n", buf);
	}
	return count;
}
static DEVICE_ATTR_WO(aicupg);

static struct attribute *aic_wri_attr[] = {
	&dev_attr_reboot_reason.attr,
	&dev_attr_sw_reset_reason.attr,
	&dev_attr_hw_reset_reason.attr,
	&dev_attr_aicupg.attr,
	NULL
};

static int aic_wri_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct nvmem_config *nvmem_cfg;
	struct nvmem_device *nvmem;
	struct aic_wri_dev *wri;
	int ret = 0;

	wri = devm_kzalloc(&pdev->dev, sizeof(struct aic_wri_dev),
			   GFP_KERNEL);
	if (!wri) {
		dev_info(&pdev->dev, "WRI devm_kzalloc fail!\n");
		return -ENOMEM;
	}

	wri->pdev = pdev;

	wri->regs = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(wri->regs)) {
		dev_info(&pdev->dev, "WRI reg error!\n");
		return PTR_ERR(wri->regs);
	}

#ifdef CONFIG_ARTINCHIP_WRI_V20
	g_sysbak_base = devm_platform_ioremap_resource(pdev, 1);
	if (IS_ERR(g_sysbak_base))
		return PTR_ERR(g_sysbak_base);
#else
	g_sysbak_base = wri->regs + SYSBAK_REG_OFFSET;
#endif

	aic_wri_status_load(wri->regs);

	wri->attrs.attrs = aic_wri_attr;
	ret = sysfs_create_group(&pdev->dev.kobj, &wri->attrs);
	if (ret) {
		dev_info(&pdev->dev, "WRI create group fail!\n");
		return ret;
	}

	nvmem_cfg = devm_kzalloc(dev, sizeof(*nvmem_cfg), GFP_KERNEL);
	if (!nvmem_cfg)
		return -ENOMEM;

	nvmem_cfg->dev = dev;
#ifdef CONFIG_ARTINCHIP_WRI_V20
	nvmem_cfg->name = "sysbak";
	nvmem_cfg->size = 16;
	nvmem_cfg->word_size = 1;
	nvmem_cfg->stride = 1;
	nvmem_cfg->priv = wri;
#else
	nvmem_cfg->name = "sysbak";
	nvmem_cfg->size = 64;
	nvmem_cfg->word_size = 4;
	nvmem_cfg->stride = 4;
	nvmem_cfg->priv = wri;
#endif
	nvmem_cfg->type = NVMEM_TYPE_BATTERY_BACKED;
	nvmem_cfg->reg_read = aic_sysbak_nvmem_read;
	nvmem_cfg->reg_write = aic_sysbak_nvmem_write;
	nvmem = devm_nvmem_register(dev, nvmem_cfg);
	if (IS_ERR(nvmem))
		return PTR_ERR(nvmem);

	platform_set_drvdata(pdev, wri);
	dev_info(&pdev->dev, "ArtInChip WRI Loaded\n");
	return PTR_ERR_OR_ZERO(nvmem);
}

static const struct of_device_id aic_wri_of_match[] = {
	{ .compatible = "artinchip,aic-wri-v2.0" },
	{ .compatible = "artinchip,aic-wri-v2.1" },
	{ /* sentinel */ }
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
