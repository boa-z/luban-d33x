#!/bin/bash
#
# Trim the rootfs before it is packed into the 7.5 MiB JFFS2 partition.
# JFFS2 needs free erase blocks for garbage collection, so the image has to
# stay well below the partition size.
#
# Usage: post-build.sh <TARGET_DIR>
#

TARGET_DIR="${1:?missing target directory}"

# iproute2 is installed with DESTDIR=$(TARGET_DIR)/usr, so its man pages,
# bash completions and tc data files end up under /usr/usr.
rm -rf "${TARGET_DIR}/usr/usr"

# Keep only the "ip" tool, the remaining iproute2 tools are not used by
# this board.
for tool in tc ss devlink rdma tipc bridge genl rtmon ifstat nstat rtacct; do
	rm -f "${TARGET_DIR}/usr/sbin/${tool}"
done

# The remote controller keymaps are only needed with an IR receiver, which
# this board does not have.
rm -rf "${TARGET_DIR}/lib/udev/rc_keymaps"

# Drop the modules of previous kernel versions, keep the most recent one.
moddir="${TARGET_DIR}/lib/modules"
if [ -d "${moddir}" ]; then
	newest=$(ls -1dt "${moddir}"/*/ 2>/dev/null | head -n 1)
	for dir in "${moddir}"/*/; do
		[ -d "${dir}" ] || continue
		[ "${dir%/}" = "${newest%/}" ] || rm -rf "${dir}"
	done
fi

exit 0
