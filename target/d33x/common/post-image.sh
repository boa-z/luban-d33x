#!/bin/bash

MKIMAGEPY=tools/scripts/mk_image.py
MKRESPRIVPY=tools/scripts/mk_private_resource.py
MKPREBOOTPROG=tools/scripts/mk_prebootprog.py
MKENVIMAGE=${HOST_DIR}/bin/mkenvimage
PINMUXCHECKPY=tools/scripts/pinmux_check.py
AMPCHECK=tools/scripts/amp_check.py
DTBDIR=${BINARIES_DIR}/u-boot.dtb
PACKAGECHECKPY=tools/scripts/package_check.py

COLOR_BEGIN="\033["
COLOR_RED="${COLOR_BEGIN}41;37m"
COLOR_YELLOW="${COLOR_BEGIN}43;30m"
COLOR_WHITE="${COLOR_BEGIN}47;30m"
COLOR_END="\033[0m"

function mk_error()
{
	echo -e "      ${COLOR_RED}$*${COLOR_END}"
}

function mk_warn()
{
	echo -e "      ${COLOR_YELLOW}$*${COLOR_END}"
}

function mk_info()
{
	echo -e "      ${COLOR_WHITE}$*${COLOR_END}"
}

function run_cmd()
{
	echo -e "      $*"
	eval $1
	if [ $? -ne 0 ] ; then
		mk_error "Run command failed: $*"
		exit 1
	fi
}

function install_file()
{
	while IFS= read -r target_file; do
	    if [ -f "$target_file" ]; then
		rm -rf ${BINARIES_DIR:?}/"$(basename ${target_file})"
		run_cmd "ln -sf ${target_file} ${BINARIES_DIR}/"
	    elif [ -d "$target_file" ]; then
		rm -rf ${BINARIES_DIR:?}/"$(basename ${target_file})"
		run_cmd "ln -sf ${target_file} ${BINARIES_DIR}/"
	    fi
	done < <(find ${TARGET_CHIP_DIR}/common/ -maxdepth 1 -name $1)

	while IFS= read -r target_file; do
	    if [ -f "$target_file" ]; then
		rm -rf ${BINARIES_DIR:?}/"$(basename ${target_file})"
		run_cmd "ln -sf ${target_file} ${BINARIES_DIR}/"
	    elif [ -d "$target_file" ]; then
		rm -rf ${BINARIES_DIR:?}/"$(basename ${target_file})"
		run_cmd "ln -sf ${target_file} ${BINARIES_DIR}/"
	    fi
	done < <(find ${TARGET_BOARD_DIR} -maxdepth 1 -name $1)
}

function mk_uboot_env()
{
	mk_info "Install uboot env source file ..."
	install_file "env.txt"
}

function mk_boot_logo()
{
	mk_info "Install uboot logo file ..."
	install_file "logo"
	mk_info "Install uboot boot logo file ..."
	install_file "boot_logo.*"
}

function install_secure_keys()
{
	mk_info "Install rsa key file ..."
	install_file "keys"
}

function install_pbp()
{
	mk_info "Install Pre-Boot-Program file ..."
	install_file "*.pbp"
}

# $1 - the source file path
# $2 - the destination file path
function install_binary()
{
	SRC_FILE=$1
	DST_FILE=$2

	if [ ! -f $SRC_FILE ]; then
		mk_warn "$SRC_FILE does not exist"
		return
	fi

	if [ -z $DST_FILE ]; then
		run_cmd "cp -f $SRC_FILE $BINARIES_DIR/"
	else
		[ -f $DST_FILE ] && rm -f $DST_FILE
		run_cmd "cp -f $SRC_FILE $DST_FILE"
	fi
}

function install_r_cpu_image()
{
	local LITE_OUTPUT
	local R_CPU_IMG

	mk_info "Install R_CPU image file ..."
	install_file "*.bin"

	# If the luban-lite SDK is linked in the top directory, install the
	# small-core image from it to overwrite the preset one
	LITE_OUTPUT="${LUBAN_PRJ_TOP_DIR}/luban-lite/output"
	if [ ! -d "${LITE_OUTPUT}" ]; then
		return 0
	fi

	R_CPU_IMG=$(find ${LITE_OUTPUT} -maxdepth 3 -type f \
			-path "*/d33x-rt_*per*/images/d33x-rt.bin" \
			-printf "%T@ %p\n" 2>/dev/null \
			| sort -rn | head -1 | cut -d' ' -f2-)
	if [ -n "${R_CPU_IMG}" ]; then
		install_binary ${R_CPU_IMG} ${BINARIES_DIR}/d33xrt.bin
	else
		mk_warn "No small-core image found in ${LITE_OUTPUT}, keep the preset one"
	fi

	return 0
}

function install_ota_image()
{
	mk_info "Install OTA recovery image file ..."
	install_file "Recovery.gz"
}

function mk_resource_private()
{
	mk_info "Install private data configuration file ..."
	install_file "ddr_init.json"

	# Generate resource private data
	PRIVATE_HEADE="PDAT"
	run_cmd "${MKRESPRIVPY} -v -c ${BINARIES_DIR}/ddr_init.json -o ${BINARIES_DIR}/ddr_init.dat"
	run_cmd "${MKPREBOOTPROG} -m ${PRIVATE_HEADE} -i ${BINARIES_DIR}/ddr_init.dat -o ${BINARIES_DIR}/ddr_init.bin"

	return 0
}

function mk_image_file()
{
	mk_info "Create image file ..."
	install_file "image_cfg*.json"
	install_file "*.its"

	# Generate image
	rm -rf ${BINARIES_DIR:?}/*.itb
	if [ -f ${BINARIES_DIR}/image_cfg_sm2_sm4_pnk.json ];then
		run_cmd "${MKIMAGEPY} -v -c ${BINARIES_DIR}/image_cfg_sm2_sm4_pnk.json -k ${BINARIES_DIR}/keys -d ${BINARIES_DIR}"
	fi
	if [ -f ${BINARIES_DIR}/image_cfg_rsa_aes_pnk.json ];then
		run_cmd "${MKIMAGEPY} -v -c ${BINARIES_DIR}/image_cfg_rsa_aes_pnk.json -k ${BINARIES_DIR}/keys -d ${BINARIES_DIR}"
	fi
	if [ -f ${BINARIES_DIR}/image_cfg.json ];then
		run_cmd "${MKIMAGEPY} -v -c ${BINARIES_DIR}/image_cfg.json -d ${BINARIES_DIR}"
	fi

	return 0
}

function pinmux_check()
{
	mk_info "Pinmux check ..."

	python3 ${PINMUXCHECKPY} ${DTBDIR}
}

function amp_check()
{
	if [ -f $AMPCHECK ]; then
		mk_info "AMP check ..."
		python3 $AMPCHECK
	fi
}

function package_check()
{
	mk_info "Package check ..."

	python3 ${PACKAGECHECKPY} ${DTBDIR}
}

function swupdate_pack_swu()
{
	local PACK_NAME="${LUBAN_CURRENT_OUT}"
	local SWU_DIR="${BINARIES_DIR}/swupdate"
	local SWU_IMAGES="${TARGET_BOARD_DIR}/swupdate/sw-images.cfg"
	mkdir -p ${SWU_DIR}

	mk_info "Pack swu ..."

	. $SWU_IMAGES

	cp "$SWU_IMAGES" "$SWU_DIR"
	rm -f "$SWU_DIR/sw-subimgs-fix.cfg"

	mk_info "Show images ..."
	echo "${swota_file_list[@]}" | sed 's/ /\n/g'

	mk_info "Do copy ..."

	for line in "${swota_file_list[@]}"; do
		ori_file=$(echo $line | awk -F: '{print $1}')
		base_name=$(basename "$line")
		fix_name=${base_name#*:}
		[ ! -f "$ori_file" ] &&  mk_info "$ori_file not exist!!" && return 1
		cp $ori_file $SWU_DIR/$fix_name
		echo $fix_name >> "$SWU_DIR/sw-subimgs-fix.cfg"
	done
	cd "$SWU_DIR" || exit 100

	mk_info "Do sha256 ..."
	cp sw-description sw-description.bk

	[ -f $SWU_DIR/sw-subimgs-fix.cfg ] && {
		while IFS= read -r line
		do
			item="$line"
			if grep -q -E "sha256 = \"@$item\"" sw-description ; then
				echo "sha256sum $item"
				item_hash=$(sha256sum "$item" | awk '{print $1}')
				sed -i "s/\(.*\)\(sha256 = \"@$item\"\)/\1sha256 = \"$item_hash\"/g" sw-description
			fi
		done < "$SWU_DIR/sw-subimgs-fix.cfg"
	}

	mk_info "Do cpio ..."
	while IFS= read -r line
	do
		echo "$line"
	done < "$SWU_DIR/sw-subimgs-fix.cfg" | cpio -ov -H crc > "$SWU_DIR/${LUBAN_CURRENT_OUT}.swu"

	mk_info "OTA image file is generated..."
	du -sh "$SWU_DIR/${LUBAN_CURRENT_OUT}.swu"

	cd - || exit 100 > /dev/null
}

function main()
{
	mk_uboot_env
	mk_boot_logo
	mk_resource_private
	install_pbp
	install_r_cpu_image
	pinmux_check
	amp_check
	package_check
	install_secure_keys
	install_ota_image
	mk_image_file
	if [ "$(grep BR2_PACKAGE_SWUPDATE=y ${BR2_CONFIG})" != "" ]; then
		swupdate_pack_swu
	fi
	date
}

main
