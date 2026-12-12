# SPDX-License-Identifier: GPL-2.0
#
# Makefile for ArtInChip SoC clk
#

obj-y	+= clk-pll.o
obj-y 	+= clk-cpu.o
obj-y	+= clk-fixed-parent-mod.o
obj-y	+= clk-multi-parent-mod.o
obj-y	+= clk-disp.o
obj-y	+= clk-reset.o
obj-$(CONFIG_CLK_ARTINCHIP_V3x) += clk-dpll.o
obj-$(CONFIG_CLK_ARTINCHIP_V3x) += aic-cmu-v3x.o
obj-$(CONFIG_CLK_ARTINCHIP_V31) += aic-cmu-v30-tables.o

