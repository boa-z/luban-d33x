# SPDX-License-Identifier: GPL-2.0+
subdir-ccflags-y += -I$(src)/hw

obj-$(CONFIG_AIC_DISP_DE) += artinchip_de.o hw/artinchip_de_hw.o
obj-$(CONFIG_AIC_DISP_DSS) += artinchip_dss.o
obj-$(CONFIG_AIC_DISP_DSS_LVDS) += artinchip_lvds.o
obj-$(CONFIG_AIC_DISP_DSS_RGB) += artinchip_rgb.o
obj-$(CONFIG_AIC_DISP_DSS_DBI) += artinchip_dbi.o hw/artinchip_dbi_hw.o
obj-$(CONFIG_AIC_DISP_DSS_MIPI_DSI) += artinchip_dsi.o
obj-$(CONFIG_AIC_DISP_DSS_TVE) += artinchip_tve.o

ifneq ($(CONFIG_SPL_BUILD),y)
obj-$(CONFIG_AIC_DISP_DE) += artinchip_display.o
endif

obj-$(CONFIG_AIC_DISP_DE) += panel/
