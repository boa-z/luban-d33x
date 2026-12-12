# Luban 源码地图

本文件为 Luban V2.0 版本的源码路径索引。

## Linux 6.6 AIC 驱动

### 系统

| 模块 | 源码目录 |
|------|----------|
| CLK 时钟框架 | `source/linux-6.6/drivers/clk/artinchip/` |
| Pinctrl 引脚复用 | `source/linux-6.6/drivers/pinctrl/artinchip/` |
| DMA | `source/linux-6.6/drivers/dma/artinchip-dma.c` |
| Mailbox  | `source/linux-6.6/drivers/mailbox/artinchip-mailbox*.c` |
| RemoteProc  | `source/linux-6.6/drivers/remoteproc/artinchip_rproc.c` |
| Watchdog | `source/linux-6.6/drivers/watchdog/artinchip_wdt.c` |
| RTC | `source/linux-6.6/drivers/rtc/rtc-artinchip.c` |
| SID/eFuse | `source/linux-6.6/drivers/nvmem/artinchip-sid.c` |
| Thermal | `source/linux-6.6/drivers/thermal/artinchip_thermal.c` |
| GPT | `source/linux-6.6/drivers/clocksource/gpt-artinchip.c` |
| AXICFG  | `source/linux-6.6/drivers/misc/artinchip-axicfg.c` |
| AHBCFG  | `source/linux-6.6/drivers/misc/artinchip-ahbcfg.c` |
| SYSCFG  | `source/linux-6.6/drivers/misc/artinchip-syscfg.c` |
| MTOP  | `source/linux-6.6/drivers/misc/artinchip-mtop.c` |
| ADCIM | `source/linux-6.6/drivers/misc/artinchip-adcim*.c` |
| WRI | `source/linux-6.6/drivers/misc/artinchip-wri*.c` |

### 多媒体

| 模块 | 源码目录 |
|------|----------|
| DSS (Display Subsystem V2.0) | `source/linux-6.6/drivers/gpu/drm/artinchip/dss/` |
| ArtVG (Vector Graphics) | `source/linux-6.6/drivers/video/artinchip/artvg/` |
| VE (Video Engine) | `source/linux-6.6/drivers/video/artinchip/ve/` |
| CSI | `source/linux-6.6/drivers/media/platform/artinchip/aic-csi/` |
| DIT (De-Interlace) | `source/linux-6.6/drivers/media/platform/artinchip/aic-dit/` |
| DVP V1.0 | `source/linux-6.6/drivers/media/platform/artinchip/aic-dvp/` |
| DVP V2.0 | `source/linux-6.6/drivers/media/platform/artinchip/aic-dvp2/` |
| DSI RX | `source/linux-6.6/drivers/media/platform/artinchip/aic-dsi-rx/` |
| LVDS RX | `source/linux-6.6/drivers/media/platform/artinchip/aic-lvds-rx/` |
| MIPI D-PHY | `source/linux-6.6/drivers/phy/artinchip/phy-aic-mipi-dphy.c` |
| LVDS PHY | `source/linux-6.6/drivers/phy/artinchip/phy-aic-lvds-phy.c` |
| USB PHY | `source/linux-6.6/drivers/phy/artinchip/phy-aic-usb.c` |
| Sound (SAI/I2S/Codec) | `source/linux-6.6/sound/soc/artinchip/` |

### 接口

| 模块 | 源码目录 |
|------|----------|
| UART | `source/linux-6.6/drivers/tty/serial/8250/8250_artinchip.c` |
| I2C  | `source/linux-6.6/drivers/i2c/busses/i2c-artinchip-master.c` |
| SPI | `source/linux-6.6/drivers/spi/spi-artinchip.c` |
| GMAC | `source/linux-6.6/drivers/net/ethernet/artinchip/` |
| MCAN | `source/linux-6.6/drivers/net/can/artinchip/` |
| CAN | `source/linux-6.6/drivers/net/can/artinchip/` |
| SDMC | `source/linux-6.6/drivers/mmc/host/artinchip_mmc.c` |
| PWM / XPWM | `source/linux-6.6/drivers/pwm/xpwm-artinchip.c` |
| EPWM | `source/linux-6.6/drivers/pwm/pwmcs-epwm-artinchip.c` |
| CAP | `source/linux-6.6/drivers/pwm/pwmcs-cap-artinchip.c` |
| RTP | `source/linux-6.6/drivers/input/touchscreen/artinchip-rtp.c` |
| ADC | `source/linux-6.6/drivers/iio/adc/artinchip-adc.c` |
| CIR | `source/linux-6.6/drivers/media/rc/artinchip-cir.c` |

### 安全

| 模块 | 源码目录 |
|------|----------|
| CE (Crypto Engine) | `source/linux-6.6/drivers/crypto/artinchip/ce/` |

## U-Boot AIC 驱动

### 系统

| 模块 | 源码目录 |
|------|----------|
| Board 初始化 | `source/uboot-2021.10/board/artinchip/` |
| CLK | `source/uboot-2021.10/drivers/clk/artinchip/` |
| Pinctrl | `source/uboot-2021.10/drivers/pinctrl/artinchip/` |
| Reset | `source/uboot-2021.10/drivers/reset/reset-artinchip*.c` |
| DRAM | `source/uboot-2021.10/drivers/ram/artinchip/` |
| DMA | `source/uboot-2021.10/drivers/dma/artinchip_dma.c` |
| Mailbox | `source/uboot-2021.10/drivers/mailbox/artinchip-mailbox*.c` |
| Watchdog | `source/uboot-2021.10/drivers/watchdog/artinchip_wdt_*.c` |
| Thermal | `source/uboot-2021.10/drivers/thermal/artinchip_thermal.c` |

### 多媒体

| 模块 | 源码目录 |
|------|----------|
| Display (DE/DSI/LVDS/RGB) | `source/uboot-2021.10/drivers/video/artinchip/display/` |
| Decoder (VE/JPEG/PNG) | `source/uboot-2021.10/drivers/video/artinchip/decoder/` |

### 接口

| 模块 | 源码目录 |
|------|----------|
| Serial (UART) | `source/uboot-2021.10/drivers/serial/serial_artinchip.c` |
| SPI | `source/uboot-2021.10/drivers/spi/artinchip_spi.c` |
| MMC | `source/uboot-2021.10/drivers/mmc/artinchip_mmc.c` |
| GPIO | `source/uboot-2021.10/drivers/gpio/gpio-artinchip.c` |
| PWM / XPWM | `source/uboot-2021.10/drivers/pwm/pwm-artinchip.c`, `xpwm-artinchip.c` |

### 安全

| 模块 | 源码目录 |
|------|----------|
| Crypto (CE) | `source/uboot-2021.10/drivers/crypto/artinchip/` |
| SID (eFuse) | `source/uboot-2021.10/drivers/misc/artinchip-sid.c` |
| SPIENC | `source/uboot-2021.10/drivers/misc/artinchip_spienc.c` |
| ADCIM | `source/uboot-2021.10/drivers/misc/artinchip-adcim.c` |
| SYSCFG | `source/uboot-2021.10/drivers/misc/artinchip-syscfg.c` |

### 其他

| 模块 | 源码目录 |
|------|----------|
| 公共头文件 | `source/uboot-2021.10/include/artinchip/` |

## OpenSBI

| 模块 | 源码目录 |
|------|----------|
| 平台代码 (generic) | `source/opensbi/platform/generic/` |
| lib/sbi | `source/opensbi/lib/sbi/` |
| lib/utils | `source/opensbi/lib/utils/` |

## 设备树

| SoC | Board | board.dts 路径 |
|-----|-------|----------------|
| d33x | per1_mmc | `target/d33x/per1_mmc/board.dts` |
| d33x | ver1_nand | `target/d33x/ver1_nand/board.dts` |

## AIC 自研软件组件 (source/artinchip/)

> Buildroot 编译配置位于 `package/artinchip/<模块名>/`，与源码目录一一对应。

| 模块 | 源码目录 | 说明 |
|------|----------|------|
| aic-mpp | `source/artinchip/aic-mpp/` | 多媒体处理平台 |
| aicp-dec | `source/artinchip/aicp-dec/` | 解码库 |
| aic-mem | `source/artinchip/aic-mem/` | 内存管理 |
| aic-authorization | `source/artinchip/aic-authorization/` | 授权管理 |
| aic-cast | `source/artinchip/aic-cast/` | 投屏 |
| aic-logo | `source/artinchip/aic-logo/` | 开机 Logo |
| gst1-plugins-aic | `source/artinchip/gst1-plugins-aic/` | GStreamer AIC 插件 |
| openssl-hwengine | `source/artinchip/openssl-hwengine/` | OpenSSL 硬件加速 |
| reg-dump | `source/artinchip/reg-dump/` | 寄存器转储工具 |
| wifimanager | `source/artinchip/wifimanager/` | WiFi 管理器 |
| http-wificonfig | `source/artinchip/http-wificonfig/` | WiFi 配置 Web |
| wifi_ap_config | `source/artinchip/wifi_ap_config/` | WiFi AP 配置 |
| wifi_p2p_config | `source/artinchip/wifi_p2p_config/` | WiFi P2P 配置 |
| p2p_auto | `source/artinchip/p2p_auto/` | P2P 自动连接 |
| selfie | `source/artinchip/selfie/` | 拍照应用 |
| libuserid | `source/artinchip/libuserid/` | 用户 ID 库 |
| lvgl-ui | `source/artinchip/lvgl-ui/` | LVGL UI |
| awtk-ui | `source/artinchip/awtk-ui/` | AWTK UI |
| qt5-plugins | `source/artinchip/qt5-plugins/` | Qt5 平台插件 (EGLFS/LinuxFB) |
| qtlauncher | `source/artinchip/qtlauncher/` | Qt 启动器 |

## 测试示例 (source/artinchip/test-*)

> Buildroot 编译配置位于 `package/artinchip/test-<模块名>/`，与源码目录一一对应。

| 模块 | 源码目录 |
|------|----------|
| test-adc | `source/artinchip/test-adc/` |
| test-audio | `source/artinchip/test-audio/` |
| test-battery | `source/artinchip/test-battery/` |
| test-blkdev | `source/artinchip/test-blkdev/` |
| test-can | `source/artinchip/test-can/` |
| test-ce | `source/artinchip/test-ce/` |
| test-clock | `source/artinchip/test-clock/` |
| test-common | `source/artinchip/test-common/` |
| test-coredump | `source/artinchip/test-coredump/` |
| test-dit | `source/artinchip/test-dit/` |
| test-dma-buf | `source/artinchip/test-dma-buf/` |
| test-dvp | `source/artinchip/test-dvp/` |
| test-efuse | `source/artinchip/test-efuse/` |
| test-eth | `source/artinchip/test-eth/` |
| test-fb | `source/artinchip/test-fb/` |
| test-gpio | `source/artinchip/test-gpio/` |
| test-gpt | `source/artinchip/test-gpt/` |
| test-i2s | `source/artinchip/test-i2s/` |
| test-iopmp | `source/artinchip/test-iopmp/` |
| test-keyadc | `source/artinchip/test-keyadc/` |
| test-key-suspend | `source/artinchip/test-key-suspend/` |
| test-libmad | `source/artinchip/test-libmad/` |
| test-mbox | `source/artinchip/test-mbox/` |
| test-mem | `source/artinchip/test-mem/` |
| test-mtop | `source/artinchip/test-mtop/` |
| test-offline-burner | `source/artinchip/test-offline-burner/` |
| test-pm-mbox | `source/artinchip/test-pm-mbox/` |
| test-qt5-plugins | `source/artinchip/test-qt5-plugins/` |
| test-rtc | `source/artinchip/test-rtc/` |
| test-rtc-alarm | `source/artinchip/test-rtc-alarm/` |
| test-sdmc | `source/artinchip/test-sdmc/` |
| test-secure-ota | `source/artinchip/test-secure-ota/` |
| test-spi | `source/artinchip/test-spi/` |
| test-touchscreen | `source/artinchip/test-touchscreen/` |
| test-tp2825 | `source/artinchip/test-tp2825/` |
| test-uart | `source/artinchip/test-uart/` |
| test-vin | `source/artinchip/test-vin/` |
| test-watchdog | `source/artinchip/test-watchdog/` |

## 板级配置

### 板级目录

| SoC | Board | 目录 |
|-----|-------|------|
| d33x | per1_mmc | `target/d33x/per1_mmc/` |
| d33x | ver1_nand | `target/d33x/ver1_nand/` |

## 构建工具

| 工具 | 路径 | 说明 |
|------|------|------|
| onestep.sh | `tools/onestep.sh` | 构建环境初始化与快捷命令 |
| oneclick.sh | `tools/scripts/oneclick.sh` | 一键部署脚本 |
| add_board.py | `tools/scripts/add_board.py` | 新增板级配置脚本 |
| del_board.py | `tools/scripts/del_board.py` | 删除板级配置脚本 |
| mk_image.py | `tools/scripts/mk_image.py` | 生成最终固件镜像 |
| mk_image_wrapper.py | `tools/scripts/mk_image_wrapper.py` | 镜像生成入口 (供 buildroot 调用) |
| get_image_cfg.py | `tools/scripts/get_image_cfg.py` | 从 image_cfg.json 提取分区参数 |
| image_cfg_parser.py | `tools/scripts/image_cfg_parser.py` | 镜像配置解析 |
| gen_sdcard_image.py | `tools/scripts/gen_sdcard_image.py` | 生成 SD 卡镜像 |
| get_nand_info.py | `tools/scripts/get_nand_info.py` | 读取 NAND 参数 |
| pinmux_check.py | `tools/scripts/pinmux_check.py` | 引脚复用冲突检查 |
| amp_check.py | `tools/scripts/amp_check.py` | AMP (多核) 配置检查 |
| get_env_info.py | `tools/scripts/get_env_info.py` | 获取环境信息 |
