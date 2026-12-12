#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
#
# Copyright (C) 2022-2023 ArtInChip Technology Co., Ltd
# Dehuang Wu <dehuang.wu@artinchip.com>

MAX_LINES=20
export LUBAN_PRJ_TOP_DIR=
LUBAN_PRJ_FFF=

backup_list=
display_list=
display_list_total=

# $1 - the command name
function _unalias()
{
	CMD=$1
	alias | grep $CMD"=" -w > /dev/null
	if [ $? -eq 0 ]; then
		unalias $CMD
	fi
}

# $1 - directory to append to PATH, ignored if it is already there
function _path_append()
{
	local dir=$1

	case ":${PATH}:" in
	*":${dir}:"*)
		;;
	*)
		export PATH=${PATH}:${dir}
		;;
	esac
}

function _clear_env()
{
	unset menuconfig
	unset mc
	unset aicupg
	unset addboard
	unset csys
	_unalias cs
	_unalias m
	_unalias c
	_unalias ab
	_unalias ma
	_unalias mc
	_unalias ms
	_unalias mu
	_unalias mb
	_unalias km
	_unalias update
}

function hmm()
{
	echo "Luban SDK commands:"
	_hline "hmm|h" "" "Get this help."
	_hline "lunch" "[keyword]" "Start with selected defconfig.e.g. lunch mmc"
	_hline "m" "" "make all modules and generate final image"
	_hline "c" "" "clean all"
	_hline "mm" "" "make module only in module's source code root directory"
	_hline "me" "" "menuconfig of the SDK"
	_hline "km" "" "menuconfig of the Linux Kernel"
	_hline "um|bm" "" "menuconfig of the U-Boot"
	_hline "croot|cr" "" "cd to SDK root directory."
	_hline "cout|co" "" "cd to build output directory."
	_hline "cbuild|cb" "" "cd to build root directory."
	_hline "ckernel|ck" "" "cd to kernel source code directory."
	_hline "cuboot|cu" "" "cd to U-Boot source code directory."
	_hline "ctarget|ct" "" "cd to target board directory."
	_hline "ccommon|cc" "" "cd to chip common directory."
	_hline "cimage|ci" "" "cd to images output directory."
	_hline "godir|gd" "[keyword]" "Go/jump to selected directory."
	_hline "genindex|gi" "[keyword]" "Generate directory list for quick jump."
	_hline "goexplorer|ge" "[keyword]" "Open explorer with selected directory."
	_hline "list" "" "List all SDK defconfig."
	_hline "list_module" "" "List all enabled modules."
	_hline "i" "" "Get current project's information."
	_hline "buildall"   "" "Build all the *defconfig in target/configs"
	_hline "rebuildall" "" "Clean and build all the *defconfig in target/configs"
	echo ""
}
alias h=hmm

function lunch()
{
	local keyword="$*"
	local defconfigs=

	_require_topdir || return 1

	cd ${LUBAN_PRJ_TOP_DIR} || return 1
	# Get the SDK's defconfig list
	defconfigs=$(_get_defconfig_list) || return 1

	select_item=
	if [ "${keyword}" != "" ]; then
		select_item=$(echo "${defconfigs}" | grep "${keyword}")
	fi
	if [ "${keyword}" == "" ] || [ "${select_item}" != "${keyword}" ]; then
		_display_list_init "${defconfigs}"
		select_item=
		_search_in_list "${keyword}"

		# Not select any defconfig, cancel lunch
		if [[ ${select_item} == "" ]]; then
			_display_list_clear
			return
		fi
	fi

	defconfig=${select_item}
	echo "make --no-print-directory -C ${LUBAN_PRJ_TOP_DIR} ${defconfig}"
	make --no-print-directory -C ${LUBAN_PRJ_TOP_DIR} ${defconfig}
	_display_list_clear
}

function croot()
{
	_require_topdir || return 1
	cd ${LUBAN_PRJ_TOP_DIR} || return 1
}
alias cr=croot

function ckernel()
{
	local kernel_dir=

	_require_lunch || return 1

	_get_linux_ver
	kernel_dir="${LUBAN_PRJ_TOP_DIR}/source/linux-"${LINUX_VER}
	cd ${kernel_dir} || return 1
}
alias ck=ckernel

function cuboot()
{
	local uboot_dir=

	_require_lunch || return 1

	_get_uboot_ver
	uboot_dir="${LUBAN_PRJ_TOP_DIR}/source/uboot-"${UBOOT_VER}
	cd ${uboot_dir} || return 1
}
alias cu=cuboot

function ctarget()
{
	local cur_out=
	local cfg=
	local target_dir=

	_require_lunch || return 1

	cur_out=$(_current_out) || return 1
	cfg=${LUBAN_PRJ_TOP_DIR}/output/${cur_out}/.config

	# Keep these exported to the shell for compatibility, but no caller
	# relies on them being set as a side effect anymore.
	LUBAN_CURRENT_OUT=${cur_out}
	LUBAN_CHIP_NAME=$(_config_get LUBAN_CHIP_NAME ${cfg})
	LUBAN_BOARD_NAME=$(_config_get LUBAN_BOARD_NAME ${cfg})

	target_dir=${LUBAN_PRJ_TOP_DIR}/target/${LUBAN_CHIP_NAME}/${LUBAN_BOARD_NAME}/
	cd ${target_dir} || return 1
}
alias ct=ctarget

function ccommon()
{
	local cur_out=
	local chip=
	local target_dir=

	_require_lunch || return 1

	cur_out=$(_current_out) || return 1
	chip=$(_config_get LUBAN_CHIP_NAME ${LUBAN_PRJ_TOP_DIR}/output/${cur_out}/.config)
	if [ -z "${chip}" ]; then
		echo "LUBAN_CHIP_NAME is not set in output/${cur_out}/.config"
		return 1
	fi

	target_dir=${LUBAN_PRJ_TOP_DIR}/target/${chip}/common/
	cd ${target_dir} || return 1
}
alias cc=ccommon

function cout()
{
	local build_dir=

	_require_lunch || return 1

	LUBAN_CURRENT_OUT=$(_current_out) || return 1
	build_dir="${LUBAN_PRJ_TOP_DIR}/output/${LUBAN_CURRENT_OUT}/"
	cd ${build_dir} || return 1
}
alias co=cout

function cimage()
{
	local target_dir=

	_require_lunch || return 1

	LUBAN_CURRENT_OUT=$(_current_out) || return 1
	target_dir="${LUBAN_PRJ_TOP_DIR}/output/${LUBAN_CURRENT_OUT}/images"
	cd ${target_dir} || return 1
}
alias ci=cimage

function cbuild()
{
	local build_dir=

	_require_lunch || return 1

	LUBAN_CURRENT_OUT=$(_current_out) || return 1
	build_dir="${LUBAN_PRJ_TOP_DIR}/output/${LUBAN_CURRENT_OUT}/build"
	cd ${build_dir} || return 1
}
alias cb=cbuild

function time_begin()
{
	start_sec=$(date +"%s")
}

function time_end()
{
	local end_sec="$(date +"%s")"
	local interval=$(($end_sec - $start_sec))
	local hour=$(($interval / 3600))
	local min=$((($interval % 3600) / 60))
	local sec=$(($interval % 60))

	printf "\t\t\t\t\tUsed time: %02d:%02d:%02d\n" $hour $min $sec
}

function time_now()
{
	TM_STR=$(date +"%Y-%m-%d %H:%M:%S")
	echo "$(date -d "$TM_STR" +%s)"
}

# $1: before, in seconds
# $2: after, in seconds
function time_diff()
{
	BEFORE=$1
	AFTER=$2

	INTERVAL=`expr $AFTER - $BEFORE`

	HOUR=`expr $INTERVAL / 3600`
	INTERVAL=`expr $INTERVAL % 3600`
	MINUTER=`expr $INTERVAL / 60`
	SECOND=`expr $INTERVAL % 60`
	printf "%02d:%02d:%02d" $HOUR $MINUTER $SECOND
}

# U-Boot/Linux use in-tree defconfig (kconfig-package with O= build). The
# defconfig file is only applied in the configure step, and it is NOT a
# dependency of any build stamp. So if user modifies xxx_defconfig and then
# runs "m" directly, the old .config would still be used silently.
#
# Compare the mtime of the defconfig source file with the .config of the last
# configure, and run <pkg>-reconfigure automatically when the defconfig is
# newer. This makes defconfig changes take effect without manually calling
# "make uboot-reconfigure / linux-reconfigure".
function _defconfig_reconfigure_check()
{
	local cur_out=
	local brcfg=
	local defname=
	local defpath=
	local dotpath=
	local pkg=

	cur_out=$(_current_out) || return
	brcfg=${LUBAN_PRJ_TOP_DIR}/output/${cur_out}/.config
	[[ ! -f ${brcfg} ]] && return

	for pkg in uboot linux; do
		if [ "${pkg}" == "uboot" ]; then
			defname=$(grep -s "^BR2_TARGET_UBOOT_BOARD_DEFCONFIG=" ${brcfg})
			defname=${defname##*=}
			defname=$(echo ${defname} | tr -d '"')
			defpath=$(ls ${LUBAN_PRJ_TOP_DIR}/source/uboot-*/configs/${defname}_defconfig 2>/dev/null | head -1)
			dotpath=$(ls ${LUBAN_PRJ_TOP_DIR}/output/${cur_out}/build/uboot-*/.config 2>/dev/null | head -1)
		else
			defname=$(grep -s "^BR2_LINUX_KERNEL_DEFCONFIG=" ${brcfg})
			defname=${defname##*=}
			defname=$(echo ${defname} | tr -d '"')
			defpath=$(ls ${LUBAN_PRJ_TOP_DIR}/source/linux-*/arch/riscv/configs/${defname}_defconfig 2>/dev/null | head -1)
			dotpath=$(ls ${LUBAN_PRJ_TOP_DIR}/output/${cur_out}/build/linux-*/.config 2>/dev/null | head -1)
		fi
		[[ -z ${defname} ]] && continue
		[[ -z ${defpath} || ! -f ${defpath} ]] && continue
		[[ -z ${dotpath} || ! -f ${dotpath} ]] && continue

		if [ ${defpath} -nt ${dotpath} ]; then
			echo "${defpath}"
			echo "is newer than ${dotpath}, run ${pkg}-reconfigure first"
			make --no-print-directory -C ${LUBAN_PRJ_TOP_DIR} ${pkg}-reconfigure
			if [ $? -ne 0 ]; then
				return 1
			fi
		fi
	done
	return 0
}

function m()
{
	local ret=

	time_begin

	_require_lunch || return 1

	_defconfig_reconfigure_check
	if [ $? -ne 0 ]; then
		return 1
	fi

	make --no-print-directory -C ${LUBAN_PRJ_TOP_DIR} all
	ret=$?
	if [ $ret -ne 0 ]; then
		return $ret
	fi
	time_end
}

# Make module in package source code root directory (rebuild)
function mm()
{
	local ret=

	time_begin

	_require_lunch || return 1

	spath=${PWD}
	spath=${spath/${LUBAN_PRJ_TOP_DIR}\//}
	if [[ "${spath##source*}" != "" ]]; then
		echo "Should use this command in package's source root directory."
		return 1
	fi
	srcpkgname=`basename ${spath}`
	pkgs=`make --no-print-directory -C ${LUBAN_PRJ_TOP_DIR} show-all-packages`
	targetname=""
	for pkg in ${pkgs}
	do
		if [ ${srcpkgname} == ${pkg} ]; then
			targetname=${pkg}
			break
		fi
		ver=${srcpkgname/${pkg}-/}
		if [[ "${ver}" == "${srcpkgname}" ]]; then
			# Not a package source
			continue
		fi
		if [[ ! "${ver}" =~ "-" ]]; then
			# Not inculde "-", it is a version name
			targetname=${pkg}
			break
		fi
	done
	if [ "${targetname}" == "" ]; then
		echo -e "\e[1;36m${srcpkgname}\e[0m is not a package."
		return 1
	fi

	make --no-print-directory -C ${LUBAN_PRJ_TOP_DIR} "${targetname}-rebuild"
	ret=$?
	if [ $ret -ne 0 ]; then
		return $ret
	fi
	time_end
}

# $1: defconfig name
# $2 - if clean before make
# Note: Must define the global variable:
#     $BUILD_CNT, $RESULT_FILE, $WARNING_FILE, $LOG_DIR
function build_one_solution()
{
	DEFCONFIG_NAME=$1
	NEED_CLEAN=$2
	WAR_CNT=0

	DEFCONFIG_NAME_SHORT=${DEFCONFIG_NAME::-10}
	LOG_FILE=${LOG_DIR}/${DEFCONFIG_NAME_SHORT}.log
	BUILD_CNT=$(expr $BUILD_CNT + 1)
	echo
	echo --------------------------------------------------------------
	echo ${SOLUTION_CNT}/${SOLUTION_TOTAL}. Build $DEFCONFIG_NAME_SHORT
	echo --------------------------------------------------------------

	# A wrong defconfig name or a failed clean leaves output/ holding the
	# previous board, so the build below would succeed on the wrong solution
	# and get reported as OK. Stop here instead and keep the reason visible
	# in result.log.
	if ! make -C ${LUBAN_PRJ_TOP_DIR} $DEFCONFIG_NAME; then
		printf "%2s) %-28s is failed: make %s failed\n" \
			$BUILD_CNT $DEFCONFIG_NAME_SHORT $DEFCONFIG_NAME >> $RESULT_FILE
		return 1
	fi

	if [ -n "$NEED_CLEAN" ]; then
		if ! make -C ${LUBAN_PRJ_TOP_DIR} clean; then
			printf "%2s) %-28s is failed: make clean failed\n" \
				$BUILD_CNT $DEFCONFIG_NAME_SHORT >> $RESULT_FILE
			return 1
		fi
	fi

	TIME1=`time_now`
	make -C ${LUBAN_PRJ_TOP_DIR} 2>&1 | tee $LOG_FILE
	TIME2=`time_now`
	INTERVAL=`time_diff $TIME1 $TIME2`

	grep "Luban is built successfully" $LOG_FILE -w > /dev/null
	if [ $? -eq 0 ]; then
		WAR_CNT=`grep -E "warning:|warning |The conflicting pin|conflicts with" $LOG_FILE -ic`
		printf "%2s) %-28s is OK. Warning: %s. Time: %s\n" \
			$BUILD_CNT $DEFCONFIG_NAME_SHORT $WAR_CNT $INTERVAL >> $RESULT_FILE
		if [ $WAR_CNT -gt 0 ]; then
			echo [$DEFCONFIG_NAME_SHORT]: >> $WARNING_FILE
			grep -E "warning:|warning |The conflicting pin|conflicts with" $LOG_FILE -i >> $WARNING_FILE

			echo >> $WARNING_FILE
		fi
		SOLUTION_OK_CNT=$(expr $SOLUTION_OK_CNT + 1)
	else
		printf "%2s) %-28s is failed. Time: %s\n" \
			$BUILD_CNT $DEFCONFIG_NAME_SHORT $INTERVAL >> $RESULT_FILE
	fi
}

# $1 - if clean before make
function build_check_all()
{
	local cur_file=${LUBAN_PRJ_TOP_DIR}/output/.current
	local saved_current=

	BUILD_CNT=0
	LOG_DIR=$LUBAN_PRJ_TOP_DIR/.log
	RESULT_FILE=$LOG_DIR/result.log
	WARNING_FILE=$LOG_DIR/warning.log

	if [ ! -d $LOG_DIR ]; then
		mkdir $LOG_DIR
	fi
	rm -f $RESULT_FILE $WARNING_FILE

	# Every "make <board>_defconfig" rewrites output/.current (see
	# package/Makefile.sdk), so a full run leaves it pointing at the last
	# board built. Keep the caller's selection and put it back at the end,
	# otherwise buildall silently switches the current project.
	[ -f ${cur_file} ] && read -r saved_current < ${cur_file}

	defconfigs=$(_get_defconfig_list) || return 1

	SOLUTION_TOTAL=$(echo $defconfigs | grep -o defconfig | wc -l)
	SOLUTION_CNT=0
	SOLUTION_OK_CNT=0
	WAR_SUM=0
	for config in $defconfigs
	do
		SOLUTION_CNT=$(expr $SOLUTION_CNT + 1)
		build_one_solution $config $1
		WAR_SUM=$(expr $WAR_SUM + $WAR_CNT)
	done
	echo -------------------------------------------------------------- >> $RESULT_FILE
	printf "Total: %d, Success: %d, Failed: %d, Warning: %d\n" \
		$SOLUTION_TOTAL $SOLUTION_OK_CNT "$(expr $SOLUTION_TOTAL - $SOLUTION_OK_CNT)" $WAR_SUM >> $RESULT_FILE

	echo
	echo --------------------------------------------------------------
	echo The build result of all solution:
	echo --------------------------------------------------------------
	cat $RESULT_FILE

	if [ -f $WARNING_FILE ]; then
		echo
		echo --------------------------------------------------------------
		echo The warning information of all solution:
		echo --------------------------------------------------------------
		cat $WARNING_FILE
		echo
	fi

	if [ -n "${saved_current}" ]; then
		printf '%s\n' "${saved_current}" > ${cur_file}
		echo "Restored current project: ${saved_current#*=}"
	else
		rm -f ${cur_file}
	fi
}

function buildall()
{
	build_check_all
}

function rebuildall()
{
	build_check_all clean
}

function c()
{
	_require_lunch || return 1

	make --no-print-directory -C ${LUBAN_PRJ_TOP_DIR} clean
}

function me()
{
	_require_lunch || return 1

	make menuconfig --no-print-directory  -C $LUBAN_PRJ_TOP_DIR
}

function km()
{
	_require_lunch || return 1

	make kernel-menuconfig --no-print-directory  -C $LUBAN_PRJ_TOP_DIR
}

function um()
{
	_require_lunch || return 1

	make uboot-menuconfig --no-print-directory  -C $LUBAN_PRJ_TOP_DIR
}
alias bm=um

function godir()
{
	local keyword="$*"
	local dir_list=

	_require_topdir || return 1
	dir_list=$(_get_dir_list)
	_display_list_init "${dir_list}"
	select_item=""
	_search_in_list "${keyword}"
	# change directory
	if [[ ! ${select_item} == "" ]]; then
		cd ${LUBAN_PRJ_TOP_DIR}/${select_item} || return 1
	fi
	_display_list_clear
}
alias gd=godir

function goexplorer()
{
	local keyword="$*"
	local dir_list=

	_require_topdir || return 1
	if [ -z "${LUBAN_PRJ_FFF}" ]; then
		echo "goexplorer needs tools/scripts/bin/fff, use godir instead"
		return 1
	fi
	dir_list=$(_get_dir_list)
	_display_list_init "${dir_list}"
	select_item=""
	_search_in_list "${keyword}"
	# open directory with fff
	[[ ! ${select_item} == "" ]] && {
		${LUBAN_PRJ_FFF} ${LUBAN_PRJ_TOP_DIR}/${select_item}
	}
	_display_list_clear
}
alias ge=goexplorer

function genindex()
{
	local keyword="$*"
	local gen_options=`printf "linux\nuboot\nthird-party\nall\n"`
	local result=
	local gen_path=
	local dir_list1=
	local dir_list2=
	local topdir_tmp=

	_require_topdir || return 1

	if [ "${keyword}" != "" ]; then
		result=$(echo "${gen_options}" | grep "${keyword}")
	fi
	if [ "${result}" == "" ]; then
		_display_list_init "${gen_options}"
		select_item=""
		_search_in_list ""
		# change directory
		if [ ! ${select_item} == "" ]; then
			result="${select_item}"
		else
			_display_list_clear
			return
		fi
	fi

	case ${result} in
		"linux")
			_get_linux_ver
			gen_path=${LUBAN_PRJ_TOP_DIR}"/source/linux-"${LINUX_VER}
		;;
		"uboot")
			_get_uboot_ver
			gen_path=${LUBAN_PRJ_TOP_DIR}"/source/uboot-"${UBOOT_VER}
		;;
		"third-party")
			gen_path=${LUBAN_PRJ_TOP_DIR}/source/third-party
		;;
		"all")
			gen_path=${LUBAN_PRJ_TOP_DIR}
		;;
	esac

	printf "Generating directory list ..."
	dir_list1=`find ${gen_path}/ -type d ! -path "*/.*"`
	topdir_tmp=${LUBAN_PRJ_TOP_DIR//\//\\\/}"\\/"
	dir_list2=`echo "${dir_list1}" | sort | sed 's/'"${topdir_tmp}"'//g'`

	echo "${dir_list2}" >${LUBAN_PRJ_TOP_DIR}/.dirlist

	printf " Done\n"
	_display_list_clear
}
alias gi=genindex

function _info()
{
	_require_lunch || return 1

	make --no-print-directory -C ${LUBAN_PRJ_TOP_DIR} info
}
alias i=_info

function list()
{
	_require_topdir || return 1

	make --no-print-directory -C ${LUBAN_PRJ_TOP_DIR} list
}

function list_module()
{
	_require_lunch || return 1

	LUBAN_CURRENT_OUT=$(_current_out) || return 1
	images_dir="${LUBAN_PRJ_TOP_DIR}/output/${LUBAN_CURRENT_OUT}/images"
	printf "Load modules information from ${LUBAN_CURRENT_OUT}\n"

	if [ ! -f ${LUBAN_PRJ_TOP_DIR}/output/${LUBAN_CURRENT_OUT}/host/bin/python3 ]; then
		echo "The SDK environment for Python3 is not prepared yet"
		make host-python3-fdt
	fi

	if [ ! -f ${images_dir}/u-boot.dtb ]; then
		echo "The u-boot.dtb file is not prepared yet"
		make b
	fi

	${LUBAN_PRJ_TOP_DIR}/output/${LUBAN_CURRENT_OUT}/host/bin/python3 \
	${LUBAN_PRJ_TOP_DIR}/tools/scripts/list_module.py -d ${images_dir}
}

function _hline()
{
	local cmd="$1"
	local opt="$2"
	local txt="$3"

	if [ "${cmd}" == "" ]; then
		printf "  ${txt}\n"
	elif [ "${opt}" == "" ]; then
		printf "  \e[1;36m%-25s\e[0m : %s\n" "${cmd}" "${txt}"
	else
		printf "  \e[1;36m%-14s\e[0m \e[0;35m%-10s\e[0m : %s\n" "${cmd}" "${opt}" "${txt}"
	fi
}

function _get_defconfig_list()
{
	local defconfigs=

	_require_topdir || return 1
	[[ -d ${LUBAN_PRJ_TOP_DIR}/target/configs/ ]] || return 1
	cd ${LUBAN_PRJ_TOP_DIR}/target/configs/ || return 1
	defconfigs=`ls -1 *_defconfig`
	cd - > /dev/null || return 1
	echo "${defconfigs}"
}

# Read the current output name from output/.current, which holds
# "LUBAN_CURRENT_OUT=<name>". The file is data, never eval it.
function _current_out()
{
	local line=

	[[ -f "${LUBAN_PRJ_TOP_DIR}/output/.current" ]] || return 1
	read -r line < "${LUBAN_PRJ_TOP_DIR}/output/.current"
	printf '%s\n' "${line#*=}"
}

# $1 - kconfig symbol, $2 - kconfig file
function _config_get()
{
	local line=

	[[ -f "$2" ]] || return 1
	while IFS= read -r line; do
		case ${line} in
			"$1="*)
				line=${line#*=}
				printf '%s\n' "${line//\"/}"
				return 0
			;;
		esac
	done < "$2"
	return 1
}

function _get_build_dir()
{
	LUBAN_CURRENT_OUT=$(_current_out) || return 1
	build_dir="${LUBAN_PRJ_TOP_DIR}/output/${LUBAN_CURRENT_OUT}/"
}

function _get_linux_ver()
{
	_get_build_dir
	DEFCONF_FILE=${build_dir}/.config

	LINUX_VER=`grep BR2_LINUX_KERNEL_VERSION $DEFCONF_FILE | awk -F '=' '{print $2}'`
	LINUX_VER=`echo ${LINUX_VER//\"/}`
}

function _get_uboot_ver()
{
	_get_build_dir
	DEFCONF_FILE=${build_dir}/.config

	UBOOT_VER=`grep BR2_TARGET_UBOOT_VERSION $DEFCONF_FILE | awk -F '=' '{print $2}'`
	UBOOT_VER=`echo ${UBOOT_VER//\"/}`
}

function _lunch_check()
{
	local cur_out=

	# Pure state query: never leave LUBAN_CURRENT_OUT behind. Callers
	# use $(...), so a side effect here would be lost anyway.
	if ! cur_out=$(_current_out); then
		echo "false"
		return
	fi
	if [ -f "${LUBAN_PRJ_TOP_DIR}/output/${cur_out}/.config" ]; then
		echo "true"
		return
	fi
	echo "false"
}

# Assertions used by the commands: print a hint and fail with a non-zero
# status, so that a script can tell "did nothing" from "succeeded".
function _require_topdir()
{
	if [ -z "${LUBAN_PRJ_TOP_DIR}" ]; then
		echo 'LUBAN_PRJ_TOP_DIR is not set, please "source tools/onestep.sh" first'
		return 1
	fi
}

function _require_lunch()
{
	if [ "$(_lunch_check)" != "true" ]; then
		echo "Not lunch project yet"
		return 1
	fi
}

function _get_dir_list()
{
	local dir_list1
	local dir_list2
	local topdir_tmp
	local build_dir
	local cur_out
	local sep

	sep="\n"

	dir_list1=`find ${LUBAN_PRJ_TOP_DIR}/package/ -type d ! -path "*/.*"`
	dir_list1+="${sep}"
	dir_list1+=`find ${LUBAN_PRJ_TOP_DIR}/target/ -type d ! -path "*/.*"`
	dir_list1+="${sep}"
	dir_list1+=`find ${LUBAN_PRJ_TOP_DIR}/dl/ -type d ! -path "*/.*"`
	dir_list1+="${sep}"
	dir_list1+=`find ${LUBAN_PRJ_TOP_DIR}/prebuilt/ -type d ! -path "*/.*"`
	dir_list1+="${sep}"
	dir_list1+=`find ${LUBAN_PRJ_TOP_DIR}/tools/ -type d ! -path "*/.*"`
	dir_list1+="${sep}"
	dir_list1+=`find ${LUBAN_PRJ_TOP_DIR}/source/ -maxdepth 1 -type d ! -path "*/.*"`
	dir_list1+="${sep}"
	dir_list1+=`find ${LUBAN_PRJ_TOP_DIR}/source/artinchip/ -maxdepth 1 -type d ! -path "*/.*"`
	dir_list1+="${sep}"
	dir_list1+=`find ${LUBAN_PRJ_TOP_DIR}/source/third-party/ -maxdepth 1 -type d ! -path "*/.*"`

	if cur_out=$(_current_out); then
		build_dir="${LUBAN_PRJ_TOP_DIR}/output/${cur_out}/build"
	fi
	if [ -d "${build_dir}" ]; then
		dir_list1+="${sep}"
		dir_list1+=`find ${build_dir}/ -maxdepth 1 -type d ! -path "*/.*"`
	fi

	topdir_tmp=${LUBAN_PRJ_TOP_DIR//\//\\\/}"\\/"
	dir_list2=`echo -e "${dir_list1}" | sort | sed 's/'"${topdir_tmp}"'//g'`

	# If cached directory list exist, load cached list
	if [ -f ${LUBAN_PRJ_TOP_DIR}/.dirlist ]; then
		local cached_list
		cached_list=`cat ${LUBAN_PRJ_TOP_DIR}/.dirlist`
		dir_list2=`echo -e "${dir_list2}\n${cached_list}" | sort -u`
	fi
	# echo -e "${dir_list2}" >debug.txt
	echo -e "${dir_list2}"
}

function _mark_topdir()
{
	local src_dir=
	local top_dir=

	# Derive the SDK root from this file's own path, not from the caller's
	# cwd: when the file is sourced, BASH_SOURCE[0] holds exactly the path
	# passed to "source", so it also works from a sub-directory.
	src_dir=$(cd "$(dirname "${BASH_SOURCE[0]}")" 2>/dev/null && pwd) || return 1
	top_dir=$(cd "${src_dir}/.." 2>/dev/null && pwd) || return 1

	if [ ! -d "${top_dir}/target" ]; then
		echo "onestep.sh: ${src_dir} is not the tools/ dir of a Luban SDK tree"
		echo 'Please "source tools/onestep.sh" in Luban SDK Root directory'
		return 1
	fi

	LUBAN_PRJ_TOP_DIR=${top_dir}
	if [ -f ${LUBAN_PRJ_TOP_DIR}/tools/scripts/bin/fff ]; then
		LUBAN_PRJ_FFF=${LUBAN_PRJ_TOP_DIR}/tools/scripts/bin/fff
	fi
}

function _setup_terminal()
{
	# Setup the terminal for the TUI.
	# '\e[?1049h': Use alternative screen buffer.
	# '\e[?7l':    Disable line wrapping.
	printf '\e[?1049h\e[?7l'

	# Hide echoing of user input
	stty -echo
}

function _reset_terminal()
{
	printf "\n"
	# Clear lines
	for ((i=0;i<MAX_LINES;i++)); {
		printf '\e[K'
		printf '\n'
	}
	# Move cursor back to input line
	((JUMPBACK_INPUTLINE=${MAX_LINES}+1))
	printf '\e[%sA' ${JUMPBACK_INPUTLINE}

	# Reset the terminal to a useable state (undo all changes).
	# '\e[K':     Clear line
	# '\e[?7h':   Re-enable line wrapping.
	# '\e[?25h':  Unhide the cursor.
	# '\e[2J':    Clear the terminal.
	# '\e[;r':    Set the scroll region to its default value.
	#             Also sets cursor to (0,0).
	# '\e[?1049l: Restore main screen buffer.
	printf '\e[K\e[?7h\e[?25h'
	# Show user input.
	stty echo
}

function _get_term_size()
{
	local max_items=
	local IFSBK=

	MAX_LINES=20
	IFSBK=${IFS}
	IFS=$' \t\n'
	# Get terminal size ('stty' is POSIX and always available).
	# This can't be done reliably across all bash versions in pure bash.
	read -r LINES COLUMNS < <(stty size)
	IFS=${IFSBK}

	# Max list items that fit in the scroll area.
	((max_items=LINES-3))
	((MAX_LINES>max_items)) &&
		MAX_LINES=${max_items}
}

function _arrow_key()
{
	case ${1} in
		# Scroll down.
		# 'B' is what bash sees when the down arrow is pressed
		# ('\e[B' or '\eOB').
		$'\e[B'|\
		$'\eOB')
			((scroll<display_list_total)) && {
				((scroll++))
				_redraw
			}
		;;

		# Scroll up.
		# 'A' is what bash sees when the up arrow is pressed
		# ('\e[A' or '\eOA').
		$'\e[A'|\
		$'\eOA')
			((scroll>0)) && {
				((scroll--))
				_redraw
			}
		;;
	esac
}

function _key_loop()
{
	local input_kw="${2}"
	local new_key
	local array

	select_item=""
	while IFS= read -rsn 1 -p $'\r\e[K'"${1}${input_kw}" new_key; do

		[[ ${new_key} == $'\e' ]] && {
			read "${read_flags[@]}" -rsn 2 new_key2

			# Esc key to exit
			[[ ${new_key2} == "" ]] && return
			_arrow_key ${new_key}${new_key2}
			continue
		}

		case ${new_key} in
			# Backspace.
			$'\177'|$'\b')
				input_kw=${input_kw%?}
			;;

			# Enter/Return/Tab
			""|$'\t')
				array=("${display_list[@]}")
				select_item=${array[$scroll]}
				return
			;;
			# Anything else, add it to read reply.
			*)
				input_kw+=${new_key}
			;;
		esac

		# Filter with keyword
		_update_display_with_kw "${input_kw}"

		scroll=0
		_redraw
	done

}

function _draw_line()
{
	# Format the list item and print it.
	local file_name=$2
	local format

	# If the list item is under the cursor.
	(($1 == scroll)) && format+="\\e[1;36;7m"

	# Escape the directory string.
	# Remove all non-printable characters.
	file_name=${file_name//[^[:print:]]/^[}

	# Clear line before changing it.
	printf '\e[K'
	printf '%b%s\e[m\n' "  ${format}" "${file_name}"
}

function _update_display_with_kw()
{
	local input_kw="$1"
	local kw=
	local match_list=

	# Filter with keyword
	if [ ! -z "${input_kw}" ]; then
		kw=${input_kw// /.*}
		kw=${kw//\\/.*}
		kw=${kw//\//\\\/}
		match_list=`echo "${backup_list}" | sed -n '/'"${kw}"'/p'`
		# debug
		# echo "${match_list}" >match.list
		IFS=$'\n' read -d '' -ra display_list <<< "${match_list}"
		# ((display_list_total=${#display_list[@]}-1))
		((display_list_total=${#display_list[@]}))

	else
		match_list=${backup_list}
		IFS=$'\n' read -d '' -ra display_list <<< "${match_list}"
		# ((display_list_total=${#display_list[@]}-1))
		((display_list_total=${#display_list[@]}))
	fi

}

function _display_list_init()
{
	local input_list="$1"

	# Save the original data in a second list as a backup.
	backup_list="${input_list}"
	_update_display_with_kw ""
}

function _display_list_clear()
{
	backup_list=""
	unset display_list
	display_list_total=0
}

function _redraw()
{
	# If no content in list, don't draw it
	[[ -z ${backup_list} ]] && return

	start_item=0
	((scroll>=MAX_LINES)) && {
		((start_item=${scroll}-${MAX_LINES}+1))
	}

	((end_item=${start_item}+${MAX_LINES}))

	# '\e[?25l': Hide the cursor.
	printf '\e[?25l\n'
	for ((i=start_item;i<end_item;i++)); {
		if [ ${i} -le ${display_list_total} ]; then
			_draw_line $i ${display_list[i]}
		else
			_draw_line $i ""
		fi
	}

	# '\e[NA':  Move cursor up N line
	# '\e[?25h': Unhide the cursor.
	printf '\e[21A\e[?25h>'
}

function _search_in_list()
{
	local keyword="$*"
	local match_list

	# Trap the exit signal (we need to reset the terminal to a useable state.)
	trap '_reset_terminal' EXIT

	# Trap the window resize signal (handle window resize events).
	trap '_get_term_size; _redraw' WINCH

	# bash 5 and some versions of bash 4 don't allow SIGWINCH to interrupt
	# a 'read' command and instead wait for it to complete. In this case it
	# causes the window to not redraw on resize until the user has pressed
	# a key (causing the read to finish). This sets a read timeout on the
	# affected versions of bash.
	# NOTE: This shouldn't affect idle performance as the loop doesn't do
	# anything until a key is pressed.
	# SEE: https://github.com/dylanaraps/fff/issues/48
	((BASH_VERSINFO[0] > 3)) &&
		read_flags=(-t 0.05)
	_get_term_size

	[[ ! -z "${keyword}" ]] && {
		_update_display_with_kw "${keyword}"
	}
	scroll=0
	_redraw

	_key_loop "> " "${keyword}"
	_reset_terminal
}

_clear_env

if ! _mark_topdir; then
	if [ "${BASH_SOURCE[0]}" != "${0}" ]; then
		return 1
	fi
	exit 1
fi

# tools/scripts/bin carries host tools (fff, rg, tig); append it once so that
# re-sourcing this file does not keep growing PATH.
_path_append "${LUBAN_PRJ_TOP_DIR}/tools/scripts/bin"

# Avoid conflict with Luban-Lite me command
type me | grep alias > /dev/null
if [ $? -eq 0 ]; then
	unalias me
fi
