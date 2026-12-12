#!/bin/sh
################################################################################
# Copyright (C) 2023-2026 Artinchip.
#
# Smoke Test for Development environment.
#
################################################################################

# $1 - module name, only test one module, optional
SCRIPT_NAME=$0
MOD_NAME=$1
BOARD_TYPE=per

RUN_TIME=`date +%Y-%m-%d_%H-%M`
RESULT_FILE=/tmp/smoketest_${RUN_TIME}.log

COLOR_BEGIN="\033["
COLOR_RED="${COLOR_BEGIN}41;37m"
COLOR_YELLOW="${COLOR_BEGIN}43;30m"
COLOR_WHITE="${COLOR_BEGIN}47;30m"
COLOR_END="\033[0m"

usage()
{
	echo "You should input as follow:"
	printf "\t$SCRIPT_NAME [Module]\n"
	printf "\tThe default board is per"
	echo
	echo "Example:"
	printf "\t$SCRIPT_NAME         # Test all modules\n"
	printf "\t$SCRIPT_NAME rtc     # Only test one module\n"
}

pr_err()
{
	echo -e "${COLOR_RED}*** $*${COLOR_END}"
}

pr_warn()
{
	echo -e "${COLOR_YELLOW}!!! $*${COLOR_END}"
}

pr_info()
{
	echo -e "${COLOR_WHITE}>>> $*${COLOR_END}"
}

run_cmd()
{
	echo
	pr_info $1
	echo
	eval $1
}

# $1 - msg
state_log()
{
	echo
	pr_info "****************************************************************"
	pr_info "Run smoketest of $1 ..."
	pr_info "****************************************************************"
	echo
	MOD_CNT=0

	printf "\nThe smoketest result of $1\n" >> $RESULT_FILE
	echo -------------------------------------------------- >> $RESULT_FILE
}

# $1 - module name
module_start()
{
	MOD_CNT=`expr $MOD_CNT + 1`
	echo
	echo $MOD_CNT. $1 smoketest ...
	echo -----------------------------------------------------------------
}

# $1 - module name
# $2 - result string
module_end()
{
	MOD_NAME=$1
	RESULT=$2
	ARG=$3

	echo
	echo -----------------------------------------------------------------
	echo $MOD_NAME $ARG is $RESULT

	if [ "x$ARG" = "x" ]; then
		printf "%2s. %-10s is %s\n" $MOD_CNT $MOD_NAME $RESULT >> $RESULT_FILE
	else
		printf "%2s. %-6s %-3s is %s\n" $MOD_CNT $MOD_NAME $ARG $RESULT >> $RESULT_FILE
	fi
}

# $1 - the full path name
dev_is_exist()
{
	if [ -c $1 ] || [ -b $1 ]; then
		ls -l $1
		return 0
	else
		pr_err "The device $1 does not exist!"
		return 1
	fi
}

# $1 - the command name
cmd_is_exist()
{
	which $1 > /dev/null
	if [ $? -eq 0 ]; then
		return 0
	else
		pr_err "The command $1 does not exist!"
		return 1
	fi
}

# $1 - the full path name
file_is_exist()
{
	if [ -f $1 ]; then
		return 0
	else
		pr_err "The file $1 does not exist!"
		return 1
	fi
}

# $1 - the full path name
folder_is_exist()
{
	if [ -d $1 ]; then
		return 0
	else
		pr_err "The folder $1 does not exist!"
		return 1
	fi
}

# $1 - the full path name
do_cat_file()
{
	run_cmd "cat $1"
	if [ $? -ne 0 ]; then
		pr_err "Failed to cat $1"
		return 1
	else
		return 0
	fi
}

# $1 - register address
readl()
{
	REG_VAL=`devmem $1 32`
}

# $1 - register address
# $2 - register value
writel()
{
	devmem $1 32 $2
}

mount_debugfs()
{
	if [ ! -d /sys/kernel/debug/clk ]; then
		mount -t debugfs none /sys/kernel/debug/
	fi
}

unmount_debugfs()
{
	if [ -d /sys/kernel/debug/clk ]; then
		umount /sys/kernel/debug/
	fi
}

smoketest_prepare()
{
	file_is_exist /usr/bin/which
	if [ $? -ne 0 ]; then
		pr_warn "Need enable ifconfig in Busybox menuconfig"
		exit 100
	fi

	LOGLEVEL=`cat /proc/sys/kernel/printk | awk '{print $1}'`
	if [ $LOGLEVEL -lt 7 ]; then
		run_cmd "echo 7 > /proc/sys/kernel/printk"
	fi
}

smoketest_exit()
{
	if [ $LOGLEVEL -lt 7 ]; then
		run_cmd "echo $LOGLEVEL > /proc/sys/kernel/printk"
	fi

	cd / > /dev/null
}

###############################################################################
# The smoketest entry of each module
# Name format: st_*
###############################################################################

st_cmu()
{
	cmd_is_exist "test_clock"
	if [ $? -ne 0 ]; then
		pr_warn "Need enable test-clock in SDK menuconfig"
		return 1
	fi

	run_cmd "test_clock -a"
	if [ $? -ne 0 ]; then
		pr_err "Failed to run test_clock"
		RET=1
	else
		RET=0
	fi

	unmount_debugfs
	return $RET
}

st_dma()
{
	folder_is_exist "/sys/module/dmatest/parameters/"
	if [ $? -ne 0 ]; then
		pr_warn "Need enable dmatest in Linux menuconfig"
		return 1
	fi

	cd /sys/module/dmatest/parameters/ || return 1
	run_cmd "echo 30 > iterations"
	run_cmd "echo 8 > max_channels"
	run_cmd "echo Y > polled"

	echo
	pr_info "Test memcpy() ..."
	run_cmd "echo 0 > dmatest"
	run_cmd "echo Y > run"
	if [ $? -ne 0 ]; then
		pr_err "Failed to run dmatest->memcpy"
		RET=1
	else
		RET=0
	fi

	ERR_CNT=`cat failures`
	if [ $ERR_CNT -gt 0 ]; then
		pr_err "There are $ERR_CNT failures in dmatest->memcpy"
		RET=1
	else
		RET=0
	fi

	echo
	pr_info "Test memset() ..."
	run_cmd "echo 1 > dmatest"
	run_cmd "echo Y > run"
	if [ $? -ne 0 ]; then
		pr_err "Failed to run dmatest->memset"
		RET=1
	else
		RET=0
	fi

	ERR_CNT=`cat failures`
	if [ $ERR_CNT -gt 0 ]; then
		pr_err "There are $ERR_CNT failures in dmatest->memset"
		RET=1
	else
		RET=0
	fi

	cd - > /dev/null || return 1
	return $RET
}

st_mtop()
{
	folder_is_exist "/sys/devices/platform/soc/*mtop"
	if [ $? -ne 0 ]; then
		pr_warn "Need enable MTOP module in Linux menuconfig"
		return 1
	fi

	cmd_is_exist "mtop"
	if [ $? -ne 0 ]; then
		pr_warn "Need enable test-mtop in SDK menuconfig"
		return 1
	fi

	run_cmd "mtop -n 1"
	if [ $? -ne 0 ]; then
		pr_warn "Failed to run mtop"
		return 1
	fi

	return 0
}

st_rtc()
{
	dev_is_exist "/dev/rtc0"
	if [ $? -ne 0 ]; then
		pr_warn "Need enable RTC in Linux menuconfig and DTS"
		return 1
	fi

	cmd_is_exist hwclock
	if [ $? -ne 0 ]; then
		pr_warn "Need enable hwclock in Busybox menuconfig"
		return 1
	fi

	run_cmd "hwclock -wu"
	if [ $? -ne 0 ]; then
		pr_err "Failed to set RTC time"
		return 1
	fi

	run_cmd "date && hwclock -u"
	if [ $? -ne 0 ]; then
		pr_err "Failed to get RTC time"
		return 1
	fi

	run_cmd "hwclock -u | grep 1970 -c > /dev/null"
	if [ $? -eq 0 ]; then
		pr_err "RTC maybe doesn't work"
		return 1
	fi

	if [ -f /usr/lib/kselftests/rtc/rtctest ]; then
		run_cmd "/usr/lib/kselftests/rtc/rtctest"
		if [ $? -ne 0 ]; then
			pr_err "rtctest failed"
			return 1
		fi
	else
		pr_warn "Need enable kselftest in SDK menuconfig to test alarm"
	fi

	return 0
}

st_tsen()
{
	folder_is_exist "/sys/class/thermal/thermal_zone0"
	if [ $? -ne 0 ]; then
		pr_warn "Need enable TSensor in Linux menuconfig and DTS"
		return 1
	fi

	ch=0
	while [ $ch -lt 2 ]
	do
		TEMP_DEV="/sys/class/thermal/thermal_zone${ch}/temp"
		do_cat_file $TEMP_DEV
		if [ $? -ne 0 ]; then
			return 1
		fi
		ch=$(expr $ch + 1)
	done

	cmd_is_exist test_adc
	if [ $? -ne 0 ]; then
		pr_warn "Need enable test-adc in SDK menuconfig"
		return 1
	fi

	run_cmd "test_adc -c 24 -t 0"
	if [ $? -ne 0 ]; then
		pr_err "Failed to run test_adc"
		return 1
	fi

	return 0
}

st_wdt()
{
	dev_is_exist "/dev/watchdog0"
	if [ $? -ne 0 ]; then
		pr_warn "Need enable Watchdog in Linux menuconfig and DTS"
		return 1
	fi

	cmd_is_exist "test_wdt"
	if [ $? -ne 0 ]; then
		pr_warn "Need enable test-watchdog in SDK menuconfig"
		return 1
	fi

	run_cmd "test_wdt -c 0 -s 12"
	if [ $? -ne 0 ]; then
		pr_err "Failed to set Watchdog timeout"
		return 1
	fi

	run_cmd "test_wdt -c 0 -g"
	if [ $? -ne 0 ]; then
		pr_err "Failed to get Watchdog timeout"
		return 1
	fi

	return 0
}

st_wri()
{
	folder_is_exist "/sys/devices/platform/soc/*wri"
	if [ $? -ne 0 ]; then
		pr_warn "Need enable WRI in Linux menuconfig"
		return 1
	fi

	do_cat_file "/sys/devices/platform/soc/*wri/reboot_reason"
	if [ $? -ne 0 ]; then
		pr_err "Failed to read reboot_reason"
		return 1
	fi

	return 0
}

st_mbox()
{
	RET=0

	dev_is_exist "/dev/remoteproc0"
	if [ $? -ne 0 ]; then
		pr_warn "Need enable remoteproc0 in Linux menuconfig and DTS"
		RET=1
	fi

	if [ $RET -eq 0 ]; then
		dev_is_exist "/dev/rpmsg0"
		if [ $? -ne 0 ]; then
			pr_warn "Need start test-mbox in remote system first!"
			RET=1
			return 1
		fi

		cmd_is_exist test_mbox
		if [ $? -ne 0 ]; then
			pr_warn "Need enable test-mbox in SDK menuconfig"
			RET=1
		fi

		run_cmd "test_mbox -d /dev/rpmsg0 -c 3"
		if [ $? -ne 0 ]; then
			pr_err "Failed to run test_mbox"
			return 1
		else
			return 0
		fi
	fi

	return $RET
}

# $1 - SDMC device NO.
# $2 - vfat / ext2 / ext4
# $3 - partition NO.
st_common_sdmc()
{
	SDMC_NO=$1
	SDMC_FS=$2

	SDMC_DEV="/dev/mmcblk"${SDMC_NO}
	dev_is_exist $SDMC_DEV
	if [ $? -ne 0 ]; then
		pr_warn "Need enable SDMC${SDMC_NO} in DTS"
		return 1
	fi

	PART_NO=$3
	if [ "x$PART_NO" = "x" ]; then
		SDMC_DEV_PART=$(ls -1 ${SDMC_DEV}p* | sed -n '$p')
	else
		SDMC_DEV_PART=${SDMC_DEV}"p"${PART_NO}
	fi

	if [ -b $SDMC_DEV_PART ]; then
		SD_BLK_DEV=$SDMC_DEV_PART
	else
		SD_BLK_DEV=$SDMC_DEV
	fi

	MOUNT_DIR=/mnt/sdmc${SDMC_NO}
	mkdir -p $MOUNT_DIR
	run_cmd "mount $SD_BLK_DEV $MOUNT_DIR"
	if [ $? -ne 0 ]; then
		pr_err "Failed to mount $SD_BLK_DEV"
		return 1
	fi

	run_cmd "cp -rf /etc/config $MOUNT_DIR"
	if [ $? -ne 0 ]; then
		pr_err "Failed to write $SD_BLK_DEV"
		return 1
	fi

	run_cmd "umount $MOUNT_DIR"
	if [ $? -ne 0 ]; then
		pr_err "Failed to umount $SD_BLK_DEV"
		return 1
	fi

	return 0
}

st_emmc()
{
	st_common_sdmc 0 ext2
}

# $1 - SDMC NO.
st_sdcard()
{
	if [ "x$1" = "x" ]; then
		pr_warn "Must given a NO. of SDMC controller"
		return 1
	fi

	st_common_sdmc $1 vfat
}

st_spi()
{
	MTD_DEV=/dev/mtd0

	dev_is_exist $MTD_DEV
	if [ $? -ne 0 ]; then
		pr_warn "Need enable SPI & Device in Linux menuconfig and DTS"
		return 1
	fi

	cmd_is_exist "flash_readtest"
	if [ $? -ne 0 ]; then
		pr_warn "Need enable mtd-utils in SDK menuconfig"
		return 1
	fi

	# Get the last partition
	MTD_DEV=`ls /dev/mtd* | grep -v ro | grep -v block | sed -n '$p'`
	run_cmd "mtdinfo $MTD_DEV"
	if [ $? -ne 0 ]; then
		pr_warn "Failed to read info of $MTD_DEV"
		return 1
	fi

	run_cmd "flash_readtest $MTD_DEV"
	if [ $? -ne 0 ]; then
		pr_err "Failed to run flash_readtest"
		return 1
	fi

	return 0
}

st_de()
{
	dev_is_exist /dev/fb0
	if [ $? -ne 0 ]; then
		pr_warn "Need enable DE in Linux menuconfig and DTS"
		return 1
	fi

	cmd_is_exist test_fb
	if [ $? -ne 0 ]; then
		pr_warn "Need enable test-fb in SDK menuconfig"
		return 1
	fi

	run_cmd "test_fb -l"
	if [ $? -ne 0 ]; then
		pr_err "Failed to run test_fb"
		return 1
	fi

	run_cmd "test_fb -s"
	if [ $? -ne 0 ]; then
		pr_err "Failed to run test_fb"
		return 1
	fi

	run_cmd "test_fb -c"
	if [ $? -ne 0 ]; then
		pr_err "Failed to run test_fb"
		return 1
	fi

	run_cmd "test_fb -K -e -v 0x3F"
	if [ $? -ne 0 ]; then
		pr_err "Failed to run test_fb"
		return 1
	fi

	run_cmd "test_fb -b"
	if [ $? -ne 0 ]; then
		pr_err "Failed to run test_fb"
		return 1
	fi

	return 0
}

st_dvp()
{
	dev_is_exist /dev/video0
	if [ $? -ne 0 ]; then
		pr_warn "Need enable DVP & OV5640 in Linux menuconfig and DTS"
		return 1
	fi

	cmd_is_exist test_dvp
	if [ $? -ne 0 ]; then
		pr_warn "Need enable test-dvp in SDK menuconfig"
		return 1
	fi

	test_dvp -r 15 -c 100
	if [ $? -ne 0 ]; then
		pr_err "Failed to run test_dvp"
		return 1
	fi

	return 0
}

st_audio()
{
	dev_is_exist /dev/snd/controlC0
	if [ $? -ne 0 ]; then
		pr_warn "Need enable Audio in Linux menuconfig and DTS"
		return 1
	fi

	file_is_exist /var/lib/alsa/asound.state
	if [ $? -ne 0 ]; then
		pr_warn "ALSA need the configuration file: asound.state"
		return 1
	fi

	cmd_is_exist alsactl
	if [ $? -ne 0 ]; then
		pr_warn "Need enable alsa-utils in SDK menuconfig"
		return 1
	fi

	run_cmd "aplay -l"
	if [ $? -ne 0 ]; then
		pr_err "Failed to run aplay"
		return 1
	fi

	aplay -l | grep "card 1"
	if [ $? -eq 0 ]; then
		CODEC_HW="-Dhw:1,0"
		CODEC_FMT="-f S16_LE -c 2 -r 48000"
		CODEC_CFG="aicsgtl5000"
	else
		CODEC_HW=""
		CODEC_FMT="-f dat"
		CODEC_CFG="-f"
	fi

	alsactl restore $CODEC_CFG /var/lib/alsa/asound.state
	if [ $? -ne 0 ]; then
		pr_warn "Failed to load configuration of ALSA"
		return 1
	fi

	run_cmd "arecord -d 10 $CODEC_HW $CODEC_FMT -t wav test.wav"
	if [ $? -ne 0 ]; then
		pr_err "Failed to run arecord"
		return 1
	fi

	run_cmd "aplay $CODEC_HW test.wav"
	if [ $? -ne 0 ]; then
		pr_err "Failed to run aplay"
		return 1
	fi

	return 0
}

st_gpio()
{
	dev_is_exist /dev/gpiochip6
	if [ $? -ne 0 ]; then
		pr_warn "Need enable pinctrl in Linux menuconfig and DTS"
		return 1
	fi

	cmd_is_exist test_gpio
	if [ $? -ne 0 ]; then
		pr_warn "Need enable test-gpio in SDK menuconfig"
		return 1
	fi

	mount_debugfs
	cd /sys/kernel/debug/pinctrl/*.pinctrl/ || return 1

	run_cmd "test_gpio -g gpiochip0 -p 6"
	if [ $? -ne 0 ]; then
		pr_err "Failed to set GPIO PA6"
		unmount_debugfs
		return 1
	fi

	PA6_CFG=`cat pinconf-pins | grep PA6`
	echo $PA6_CFG | grep input
	if [ $? -ne 0 ]; then
		pr_err "The current config of PA6 is not input: $PA6_CFG"
		unmount_debugfs
		return 1
	fi

	cd - > /dev/null || return 1
	unmount_debugfs
	return 0
}

st_mac()
{
	cmd_is_exist ifconfig
	if [ $? -ne 0 ]; then
		pr_warn "Need enable ifconfig in Busybox menuconfig"
		return 1
	fi

	run_cmd "ifconfig -a | grep eth0"
	if [ $? -ne 0 ]; then
		pr_err "Ethernet device is unavailable"
		pr_warn "Need enable GMAC in Linux menuconfig and DTS"
		return 1
	fi

	run_cmd "ifconfig eth0 up"
	if [ $? -ne 0 ]; then
		pr_err "Failed to enable eth0"
		return 1
	fi
	sleep 5

	run_cmd "ifconfig eth0 192.168.1.200"
	if [ $? -ne 0 ]; then
		pr_err "Failed to set eth0 IP"
		return 1
	fi

	cmd_is_exist ping
	if [ $? -eq 0 ]; then
		run_cmd "ping 192.168.1.3 -c 3"
		if [ $? -ne 0 ]; then
			pr_err "Failed to ping"
			return 1
		fi
	fi

	run_cmd "ifconfig eth0 down"
	if [ $? -ne 0 ]; then
		pr_err "Failed to disable eth0"
		return 1
	fi

	return 0
}

st_gpai()
{
	folder_is_exist /sys/devices/platform/soc/*.gpai/iio:device0
	if [ $? -ne 0 ]; then
		pr_warn "Need enable GPAI in Linux menuconfig and DTS"
		return 1
	fi

	cmd_is_exist test_adc
	if [ $? -ne 0 ]; then
		pr_warn "Need enable test-adc in SDK menuconfig"
		return 1
	fi

	run_cmd "test_adc -c 23 -t 1"
	if [ $? -ne 0 ]; then
		pr_err "Failed to run test_adc"
		return 1
	fi

	return 0
}

st_rtp()
{
	dev_is_exist /dev/input/event0
	if [ $? -ne 0 ]; then
		pr_warn "Need enable RTP in Linux menuconfig and DTS"
		return 1
	fi

	cmd_is_exist test_adc
	if [ $? -ne 0 ]; then
		pr_warn "Need enable test-adc in SDK menuconfig"
		return 1
	fi

	run_cmd "test_adc -d /dev/input/event0 -c 28 -t 0"
	if [ $? -ne 0 ]; then
		pr_err "Failed to run test_adc"
		return 1
	fi

	return 0
}

st_canfd()
{
	cmd_is_exist ifconfig
	if [ $? -ne 0 ]; then
		pr_warn "Need enable ifconfig in menuconfig"
		return 1
	fi

	run_cmd "ifconfig -a | grep can0"
	if [ $? -ne 0 ]; then
		pr_err "CANFD device is unavailable"
		pr_warn "Need enable CANFD in Linux menuconfig and DTS"
		return 1
	fi

	return 0
}

# $1 - controller name
st_common_pwm()
{
	PWM_DEV="/sys/class/pwm/pwmchip"${1}
	CTL_NAME=$1

	ls /sys/class/pwm/pwmchip* -l | grep "0.${CTL_NAME}"
	if [ $? -ne 0 ]; then
		pr_warn "Need enable $CTL_NAME in Linux menuconfig and DTS"
		return 1
	fi

	PWM_DEV=`ls /sys/class/pwm/pwmchip* -l | grep "0.${CTL_NAME}" | sed 1q | awk '{print $9}'`
	if [ "x$PWM_DEV" = "x" ]; then
		pr_err "No $CTL_NAME device is available"
		return 1
	fi
	pr_info "Found $PWM_DEV, try to access it ..."

	echo 0 > $PWM_DEV/export
	if [ $? -ne 0 ]; then
		pr_err "Failed to set $PWM_DEV/export"
		return 1
	fi

	run_cmd "echo 1000000 > $PWM_DEV/pwm0/period"
	if [ $? -ne 0 ]; then
		pr_err "Failed to set $PWM_DEV/period"
		return 1
	fi
	run_cmd "echo 200000 > $PWM_DEV/pwm0/duty_cycle"
	if [ $? -ne 0 ]; then
		pr_err "Failed to set $PWM_DEV/duty_cycle"
		return 1
	fi
	run_cmd "echo 1 > $PWM_DEV/pwm0/enable"
	if [ $? -ne 0 ]; then
		pr_err "Failed to enable $PWM_DEV"
		return 1
	fi

	sleep 3
	run_cmd "echo 0 > $PWM_DEV/pwm0/enable"
	if [ $? -ne 0 ]; then
		pr_err "Failed to disable $PWM_DEV"
		return 1
	fi

	echo 0 > $PWM_DEV/unexport
	if [ $? -ne 0 ]; then
		pr_err "Failed to set $PWM_DEV/unexport"
		return 1
	fi
	return 0
}

st_pwm()
{
	st_common_pwm pwm
}

st_xpwm()
{
	st_common_pwm xpwm
}

st_cap()
{
	st_common_pwm cap
}

st_i2c()
{
	cmd_is_exist i2cdetect
	if [ $? -ne 0 ]; then
		pr_warn "Need enable i2c-tools in SDK menuconfig"
		return 1
	fi

	run_cmd "i2cdetect -l"
	if [ $? -ne 0 ]; then
		pr_err "No I2C controller found"
		return 1
	fi

	run_cmd "i2cdetect -y -r 0"
	if [ $? -ne 0 ]; then
		pr_err "Faile to scan device of I2C0"
		return 1
	fi

	run_cmd "i2cdetect -y -r 1"
	if [ $? -ne 0 ]; then
		pr_err "Faile to scan device of I2C1"
		return 1
	fi

	return 0
}

# $1 - UART NO.
st_uart()
{
	UART_DEV="/dev/ttyS"$1

	dev_is_exist $UART_DEV
	if [ $? -ne 0 ]; then
		pr_warn "Need enable UART${1} in DTS"
		return 1
	fi

	cmd_is_exist test_uart
	if [ $? -ne 0 ]; then
		pr_warn "Need enable test-uart in SDK menuconfig"
		return 1
	fi

	run_cmd "test_uart -c $UART_DEV 9600"
	if [ $? -ne 0 ]; then
		pr_warn "Be sure the TX and RX are looped back physically"
		return 1
	fi

	run_cmd "test_uart -c $UART_DEV 921600"
	if [ $? -ne 0 ]; then
		pr_warn "Be sure the TX and RX are looped back physically"
		return 1
	fi

	return 0
}

st_usbh()
{
	UDISK_DEV=/dev/sda

	dev_is_exist $UDISK_DEV
	if [ $? -ne 0 ]; then
		pr_warn "No USB Storage found. Need enable USBH in Linux menuconfig and DTS"
		return 1
	fi

	UDISK_DEV=$(ls -1 /dev/sda* | sed -n '$p')

	mkdir -p /mnt/u
	run_cmd "mount $UDISK_DEV /mnt/u"
	if [ $? -ne 0 ]; then
		pr_err "Failed to mount USB Storage"
		return 1
	fi

	run_cmd "cp -rf /etc/config /mnt/u/"
	if [ $? -ne 0 ]; then
		pr_err "Failed to write $UDISK_DEV"
		return 1
	fi

	run_cmd "umount /mnt/u"
	if [ $? -ne 0 ]; then
		pr_err "Failed to umount $UDISK_DEV"
		return 1
	fi

	return 0
}

st_usbd()
{
	if [ "$(ps | grep -v grep | grep adbd -c)" = "1" ]; then
		echo ADBD is already running
		return 0
	fi

	dd if=/dev/zero of=/tmp/mass.img bs=128K count=132
	losetup /dev/loop0 /tmp/mass.img
	mkdir /tmp/media
	mkfs.vfat /dev/loop0
	mount -t vfat /dev/loop0 /tmp/media/
	cp /linuxrc /tmp/media
	sync

	if [ ! -d /sys/kernel/config/usb_gadget ]; then
		mount -t configfs none /sys/kernel/config
	fi
	cd /sys/kernel/config/usb_gadget || return 1
	mkdir g_mass
	cd g_mass || return 1
	echo "0x200" > bcdUSB
	echo "0x100" > bcdDevice
	echo "0x1234" > idVendor
	echo "0x5678" > idProduct
	mkdir configs/c1.1
	mkdir functions/mass_storage.0
	echo /dev/loop0 > functions/mass_storage.0/lun.0/file
	mkdir strings/0x409
	echo "0123456789ABCDEF" > strings/0x409/serialnumber
	echo "river" > strings/0x409/manufacturer
	echo "river_msc" > strings/0x409/product
	mkdir configs/c1.1/strings/0x409
	echo "abc" > configs/c1.1/strings/0x409/configuration
	ln -s functions/mass_storage.0 configs/c1.1
	echo "`ls /sys/class/udc`" > UDC
	if [ $? -ne 0 ]; then
		pr_err "Failed to load USB device as a mass storage"
		return 1
	fi
}

st_sid()
{
	folder_is_exist /sys/bus/nvmem/devices/aic-efuse0
	if [ $? -ne 0 ]; then
		pr_warn "Need enable SID in Linux menuconfig"
		return 1
	fi

	run_cmd "hexdump /sys/bus/nvmem/devices/aic-efuse0/nvmem"
	if [ $? -ne 0 ]; then
		pr_err "Failed to read SID nvmem"
		return 1
	fi

	return 0
}

# $1 - module name
# $2 - read register for test
# $3 - write register for test
check_se_mod()
{
	SE_MOD=$1
	RD_REG=$2
	WR_REG=$3
	EXPECT_VAL="0xFFFFFFFF"

	printf "\nCheck the protection of $SE_MOD:\n"

	printf "\t1. Try to read $RD_REG\n"
	readl $RD_REG
	if [ "$REG_VAL" = "$EXPECT_VAL" ]; then
		printf "\t\tOK, $RD_REG is not readable\n"
	else
		pr_warn "In $SE_MOD, $RD_REG is readable, value is $REG_VAL"
		PT_RET=1
	fi

	printf "\t2. Try to read & write $WR_REG\n"
	readl $WR_REG
	if [ "$REG_VAL" = "$EXPECT_VAL" ]; then
		printf "\t\tOK, $WR_REG is not readable\n"
	else
		pr_warn "In $SE_MOD, $WR_REG is readable, value is $REG_VAL"
		PT_RET=1
	fi

	writel $WR_REG 0x12341234
	readl $WR_REG
	if [ "$REG_VAL" = "$EXPECT_VAL" ]; then
		printf "\t\tOK, $WR_REG is not writable\n"
	else
		pr_warn "In $SE_MOD, $WR_REG is writable, value is $REG_VAL"
		PT_RET=1
	fi
}

st_sess()
{
	cmd_is_exist devmem
	if [ $? -ne 0 ]; then
		pr_warn "Need enable devmem in Busybox menuconfig"
		return 1
	fi

	PT_RET=0
	#            Module     TEST_RD_REG  TEST_WR_REG
	check_se_mod SE_BROM    0xF0000000   0xF0000000
	check_se_mod SE_SRAM    0xF0040000   0xF0040000
	check_se_mod SE_DMA     0xF10000FC   0xF1000000
	check_se_mod SE_CE      0xF1020000   0xF1020000
	check_se_mod SE_SPI     0xF13F0000   0xF13F0004
	check_se_mod SE_MBOX    0xF1FF0FFC   0xF1FF0000
	check_se_mod SE_WDOG    0xF8000FFC   0xF8000000
	check_se_mod SE_SID     0xF80100FC   0xF8010000
	check_se_mod SE_I2C     0xF82200FC   0xF8220000
	check_se_mod SE_GPIO    0xF8700FFC   0xF8700004
	check_se_mod SE_SPIENC  0xF8F00FFC   0xF8F00000
	check_se_mod SE_IOPMP   0xF8FF0000   0xF8FF0004

	return $PT_RET
}

# $1 - module name
# $2 - CLK_REG
# $3 - VER_REG
# $4 - TEST_REG
# $5 - EXPECT_VAL
check_reg()
{
	PT_NAME=$1
	CLK_REG=$2
	VER_REG=$3
	TEST_REG=$4
	EXPECT_VAL=$5

	printf "\nCheck the register of $PT_NAME:\n"

	printf "\t1. Enable the clk of $PT_NAME\n"
	writel $CLK_REG 0x3100

	printf "\t2. Check the verion of $PT_NAME\n"
	readl $VER_REG
	if [ "$REG_VAL" = "0x00000000" ]; then
		pr_warn "The version of $PT_NAME is $REG_VAL"
		PT_RET=1
	else
		printf "\t\tVersion: $REG_VAL\n"
	fi

	printf "\t3. Check the value of $TEST_REG\n"
	readl $TEST_REG
	if [ ! "$REG_VAL" = "$EXPECT_VAL" ]; then
		pr_warn "The value of $TEST_REG is $REG_VAL, expect $EXPECT_VAL"
		PT_RET=1
	else
		printf "\t\t$TEST_REG: $REG_VAL\n"
		return
	fi

	printf "\t4. Try to write $TEST_REG\n"
	writel $TEST_REG 0xFFFFFFFF
	readl $TEST_REG
	if [ "$REG_VAL" = "0x00000000" ]; then
		pr_warn "The register $REG_VAL can not be written"
		PT_RET=1
	else
		printf "\t\t$TEST_REG: $REG_VAL\n"
	fi
}

# $1 - module name
# $2 - argument1
smoketest()
{
	MOD_NAME=`echo $1 | tr a-z A-Z`
	module_start $MOD_NAME

	st_$1 $2
	if [ $? -eq 0 ]; then
		module_end $MOD_NAME "OK" $2
	else
		module_end $MOD_NAME "Failed" $2
	fi
}

###############################################################################
# The main process of smoketest
###############################################################################

if [ $# -gt 3 ]; then
	usage
	exit 1

elif [ $# -gt 0 ]; then

	if [ "$BOARD_TYPE" = "help" ]; then
		usage
		exit 0
	fi

	BOARD_TYPE=`echo $1 | tr a-z A-Z`
	if [ ! "$BOARD_TYPE" = "VU" ] && [ ! "$BOARD_TYPE" = "KU" ]; then
		pr_err "Invalid board type: $BOARD_TYPE"
		exit 2
	fi

else
	BOARD_TYPE=KU
fi

smoketest_prepare

echo The current board: $BOARD_TYPE

# Only test one module
if [ ! "x$MOD_NAME" = "x" ]; then
	MOD_CNT=0
	smoketest $MOD_NAME $3
	exit $?
fi

printf "--------------- Smoketest report -----------------\n\n" > $RESULT_FILE
printf "Board type : $BOARD_TYPE\n" >> $RESULT_FILE
printf "Test Time  : $RUN_TIME\n" >> $RESULT_FILE

state_log "System module"

smoketest cmu
smoketest dma
smoketest mtop
smoketest rtc
smoketest tsen
smoketest wdt
smoketest wri
smoketest mbox

state_log "Storage module"

smoketest emmc
smoketest sdcard 1
smoketest spi

state_log "Multimedia module"

if [ "$BOARD_TYPE" = "VU" ]; then
	smoketest de
	smoketest dvp
fi
smoketest audio

state_log "Connectivity module"

smoketest gpio
smoketest mac
smoketest gpai
smoketest rtp
smoketest canfd
smoketest i2c
smoketest xpwm
smoketest pwm
smoketest cap
smoketest uart 2
smoketest uart 3
smoketest usbh
smoketest usbd

state_log "Security module"

smoketest sid

smoketest_exit

printf "\nTest report is saved in $RESULT_FILE:\n\n"
cat $RESULT_FILE
