
ccflags-$(CONFIG_ARTINCHIP_MCAN_DEBUG) = -O0
ccflags-$(CONFIG_ARTINCHIP_MCAN_DEBUG) += -DDEBUG

obj-$(CONFIG_ARTINCHIP_MCAN) += aic_mcan_dev.o
obj-$(CONFIG_AIC_RPMSG_CAN) += aic_rpmsg_can.o

aic_mcan_dev-y := aic_mcan.o aic_mcan_platform.o aic_mcan_tsu.o
