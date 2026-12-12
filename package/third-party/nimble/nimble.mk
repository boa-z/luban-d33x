################################################################################
#
# nimble
#
################################################################################

NIMBLE_VERSION = 1.8.0
NIMBLE_FILE_VERSION := $(NIMBLE_VERSION)
NIMBLE_SOURCE = nimble-$(NIMBLE_FILE_VERSION).tar.gz
# Bare name, not an URL: the tarball is shipped in dl/nimble/ and the download
# step short-circuits on the cached file (there is no .hash, so check-hash
# returns 0 and nothing is fetched). Same pattern as aic8800_fw.
NIMBLE_SITE = nimble
# The tarball is the upstream NimBLE tree with the ArtInChip port files (Linux
# UART transport, the logcfg shim, Makefile.linux) already in it. Further
# ArtInChip changes are carried as patches from this directory and applied on
# top of the extracted tree; see 0001-nimble-bt-auto-connect-after-reboot.patch
# (bond persistence across reboot).
NIMBLE_ENABLE_PATCH = YES
NIMBLE_LICENSE = Apache-2.0
NIMBLE_LICENSE_FILES = LICENSE

NIMBLE_INSTALL_STAGING = YES
NIMBLE_INSTALL_TARGET = YES

# Headers live in a dozen directories with overlapping top-level names (notably
# two different syscfg/syscfg.h), so they are staged under a versioned prefix
# that mirrors the source layout instead of being flattened into usr/include.
NIMBLE_HDR_DIR = $(STAGING_DIR)/usr/include/nimble-$(NIMBLE_FILE_VERSION)
NIMBLE_HDR_INCS = \
	nimble/include \
	nimble/host/include \
	nimble/host/services/ans/include \
	nimble/host/services/bas/include \
	nimble/host/services/bleuart/include \
	nimble/host/services/dis/include \
	nimble/host/services/gap/include \
	nimble/host/services/gatt/include \
	nimble/host/services/ias/include \
	nimble/host/services/lls/include \
	nimble/host/services/tps/include \
	nimble/host/store/ram/include \
	nimble/host/util/include \
	nimble/transport/include \
	nimble/transport/common/hci_h4/include \
	porting/nimble/include \
	porting/npl/linux/include \
	porting/examples/linux/include \
	ext/tinycrypt/include

# Compile-time defaults for the HCI serial port. Both can still be overridden
# at run time via the NIMBLE_HCI_UART_DEV / NIMBLE_HCI_UART_BAUD env vars.
#
# Only pass a -D when the option was actually set: when the package is not
# selected from kconfig the sub-options expand to nothing, and an empty -D
# would define the macro as "" (or as nothing at all) rather than leaving the
# source's own default in place.
NIMBLE_HCI_UART_DEV := $(call qstrip,$(BR2_PACKAGE_NIMBLE_HCI_UART_DEV))
NIMBLE_HCI_UART_BAUD := $(call qstrip,$(BR2_PACKAGE_NIMBLE_HCI_UART_BAUD))

NIMBLE_CFLAGS =
ifneq ($(NIMBLE_HCI_UART_DEV),)
NIMBLE_CFLAGS += -DNIMBLE_HCI_UART_DEV=\"$(NIMBLE_HCI_UART_DEV)\"
endif
ifneq ($(NIMBLE_HCI_UART_BAUD),)
NIMBLE_CFLAGS += -DNIMBLE_HCI_UART_BAUD=$(NIMBLE_HCI_UART_BAUD)
endif

# Compile-time default for the log threshold, overridable at run time via the
# NIMBLE_LOG_LEVEL env var. Guarded for the same reason as the two above: an
# empty -D would define the macro to nothing and take the source's own
# fallback with it.
NIMBLE_LOG_LEVEL := $(call qstrip,$(BR2_PACKAGE_NIMBLE_LOG_LEVEL))
ifneq ($(NIMBLE_LOG_LEVEL),)
NIMBLE_CFLAGS += -DNIMBLE_LOG_LEVEL=\"$(NIMBLE_LOG_LEVEL)\"
endif

# Which sample application to build alongside the library, if any. Makefile.linux
# looks for these markers in CFLAGS_EXTRA; "none" simply passes none of them.
ifeq ($(BR2_PACKAGE_NIMBLE_SAMPLE_DEMO),y)
NIMBLE_CFLAGS += -DNIMBLE_SAMPLE_DEMO
NIMBLE_SAMPLE_BIN = nimble-demo
endif
ifeq ($(BR2_PACKAGE_NIMBLE_SAMPLE_SELFIE),y)
NIMBLE_CFLAGS += -DNIMBLE_SAMPLE_SELFIE
NIMBLE_SAMPLE_BIN = selfie
endif
ifeq ($(BR2_PACKAGE_NIMBLE_SAMPLE_HIDTOUCH),y)
NIMBLE_CFLAGS += -DNIMBLE_SAMPLE_HIDTOUCH
NIMBLE_SAMPLE_BIN = hidtouch
endif
ifeq ($(BR2_PACKAGE_NIMBLE_SAMPLE_BLECLIENT),y)
NIMBLE_CFLAGS += -DNIMBLE_SAMPLE_BLECLIENT
NIMBLE_SAMPLE_BIN = bleclient
endif

# What S40nimble should start, which is not always what gets installed:
# bleclient is a one-shot tool the operator runs from the console, so leaving
# a daemon name in /etc/default/nimble would start a scan at every boot for no
# reason. With it selected the file gets an empty NIMBLE_DAEMON and the init
# script's own fallback -- and its liveness check -- keep it from running.
ifneq ($(BR2_PACKAGE_NIMBLE_SAMPLE_BLECLIENT),y)
NIMBLE_DAEMON_BIN = $(NIMBLE_SAMPLE_BIN)
endif

# Makefile.linux is the same one build.sh drives; here the toolchain and output
# paths are passed in explicitly because buildroot builds out of
# output/<board>/build/ rather than from the source directory.
define NIMBLE_BUILD_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) -C $(@D) -f Makefile.linux \
		CROSS=$(TARGET_CROSS) \
		SYSROOT=$(STAGING_DIR) \
		OUT=$(@D)/output-build \
		CFLAGS_EXTRA='$(NIMBLE_CFLAGS)' \
		all
endef

define NIMBLE_INSTALL_STAGING_CMDS
	$(INSTALL) -D -m 0644 $(@D)/output-build/libnimble.a \
		$(STAGING_DIR)/usr/lib/libnimble.a
	$(INSTALL) -d $(NIMBLE_HDR_DIR)
	cd $(@D) && $(TAR) cf - $(NIMBLE_HDR_INCS) | $(TAR) xf - -C $(NIMBLE_HDR_DIR)
endef

define NIMBLE_INSTALL_TARGET_CMDS
	# Drop every sample binary first. Buildroot only copies files in, so
	# switching the selection would otherwise leave the previous sample behind
	# in the image -- it is a plain file in TARGET_DIR that nothing owns once
	# this package stops installing it.
	rm -f $(addprefix $(TARGET_DIR)/usr/bin/,nimble-demo selfie hidtouch bleclient)
	$(if $(NIMBLE_SAMPLE_BIN), \
		$(INSTALL) -D -m 0755 $(@D)/output-build/$(NIMBLE_SAMPLE_BIN) \
			$(TARGET_DIR)/usr/bin/$(NIMBLE_SAMPLE_BIN))
endef

define NIMBLE_INSTALL_INIT_SYSV
	$(INSTALL) -m 0755 -D package/third-party/nimble/S40nimble \
		$(TARGET_DIR)/etc/init.d/S40nimble
	$(INSTALL) -m 0644 -D package/third-party/nimble/nimble.default \
		$(TARGET_DIR)/etc/default/nimble
	# Point the init script at the sample that was installed. With no sample
	# selected this empties the value, leaving the fallback in S40nimble.
	$(SED) 's|^NIMBLE_DAEMON=.*|NIMBLE_DAEMON="$(NIMBLE_DAEMON_BIN)"|' \
		$(TARGET_DIR)/etc/default/nimble
	# With bleclient selected there is no daemon at all, so turn the service
	# off as well: otherwise the script falls back to a name that is not in
	# the image and reports a failure at every boot.
	$(if $(BR2_PACKAGE_NIMBLE_SAMPLE_BLECLIENT), \
		$(SED) 's|^NIMBLE_START=.*|NIMBLE_START="no"|' \
			$(TARGET_DIR)/etc/default/nimble)

	# State directory for the RAM store's bond file; see BLE_STORE_RAM_PATH in
	# nimble/host/store/ram/src/ble_store_ram.c. Primed here so it is present in
	# the image; the store also creates it on demand at runtime.
	mkdir -p $(TARGET_DIR)/var/lib/nimble
endef

# Use the SDK's standard third-party flow, the same as wpa_supplicant: the
# tarball is extracted into source/third-party/nimble-1.8.0 by the package's
# extract step, and the patch step applies this directory's *.patch files
# there in place (SRCROOT/.stamp_patched, SRCROOT/.applied_patches_list).
# Buildroot then hardlinks the patched tree into
# output/<board>/build/nimble-1.8.0 and compiles there, so the patches are
# visible in the source tree and standalone builds (./build.sh,
# make -f Makefile.linux) compile them too.
#
# `make nimble-clean` removes only the build directory; the extracted, patched
# tree stays. The patch step is keyed on SRCROOT/.stamp_patched, so to pick up
# a modified patch set run `make nimble-distclean` (removes the tree, extracts
# the tarball again, re-applies the patches). Like every other third-party
# package, local edits under the source tree do not survive that.
$(eval $(generic-package))

# The generic source-update check hardlinks the source tree into the build
# directory. If it runs before the patch step -- the tree was extracted by a
# previous build but SRCROOT/.stamp_patched is missing -- the build directory
# gets pristine copies of the patched files, and because patch replaces files
# (new inode) those copies never see the patched content. The build would then
# silently compile unpatched code. Force the patch step first so the hardlinks
# are always made from the patched tree.
$(NIMBLE_DO_SOURCE_CHECK): $(NIMBLE_TARGET_PATCH)
