# SPDX-License-Identifier: GPL-2.0

ccflags-y += -DDEBUG

artinchipdrm-y := \
	artinchip_drm_drv.o \
	artinchip_drm_logo.o \
	artinchip_de.o \
	artinchip_disp_enhance.o \
	artinchip_plane.o \
	artinchip_cmdq_helper.o \
	artinchip_mipi_dbi_host.o \

artinchipdrm-$(CONFIG_ARTINCHIP_LVDS)     += artinchip_lvds.o
artinchipdrm-$(CONFIG_ARTINCHIP_RGB)      += artinchip_rgb.o
artinchipdrm-$(CONFIG_ARTINCHIP_MIPI_DBI) += artinchip_dbi.o
artinchipdrm-$(CONFIG_ARTINCHIP_MIPI_DSI) += artinchip_dsi.o
artinchipdrm-$(CONFIG_ARTINCHIP_TVE)      += artinchip_tve.o

obj-$(CONFIG_DRM_ARTINCHIP) += artinchipdrm.o
