
ccflags-y := -O0
ccflags-y += -I $(srctree)/drivers/media/common

aic-lvds-rx-$(CONFIG_VIDEO_ARTINCHIP_LVDS_RX_V10) += aic_lvds_rx_of.o
aic-lvds-rx-$(CONFIG_VIDEO_ARTINCHIP_LVDS_RX_V10) += aic_lvds_rx.o
aic-lvds-rx-$(CONFIG_VIDEO_ARTINCHIP_LVDS_RX_V10) += aic_lvds_rx_hw.o
aic-lvds-rx-$(CONFIG_VIDEO_ARTINCHIP_LVDS_RX_V10) += aic_lvds_rx_buf.o
aic-lvds-rx-$(CONFIG_VIDEO_ARTINCHIP_LVDS_RX_V10) += aic_lvds_rx_video.o

obj-$(CONFIG_VIDEO_ARTINCHIP_LVDS_RX) += aic-lvds-rx.o
