AIC8800_FW_VERSION = 3.1
AIC8800_FW_SOURCE = aic8800_fw-$(AIC8800_FW_VERSION).tar.gz
AIC8800_FW_SITE = aic8800_fw
AIC8800_FW_ENABLE_TARBALL = YES
AIC8800_FW_ENABLE_PATCH = NO
AIC8800_FW_INSTALL_STAGING = YES

# CMakeLists.txt references aic8800D80DC but real directory is aic8800DC
define AIC8800_FW_FIX_DC_SYMLINK
	ln -sfn aic8800DC $(AIC8800_FW_SRCDIR)/aic8800D80DC
endef
AIC8800_FW_PRE_CONFIGURE_HOOKS += AIC8800_FW_FIX_DC_SYMLINK

# firmware file lists per chip variant, matching source/third-party/aic8800_fw-2.0/<chip>/
AIC8800_FW_FILES_aic8800 = \
	aic_userconfig.txt \
	fmacfw.bin \
	fmacfwbt.bin \
	fmacfw_8800m_custmsg.bin \
	fmacfw_patch.bin \
	fmacfw_rf.bin \
	fw_adid.bin \
	fw_adid_u03.bin \
	fw_patch.bin \
	fw_patch_u03.bin \
	fw_patch_test.bin \
	fw_patch_table.bin \
	fw_patch_table_u03.bin

AIC8800_FW_FILES_aic8800D80 = \
	aic_powerlimit_8800d80.txt \
	aic_userconfig_8800d80.txt \
	fmacfw_8800d80_h_u02.bin \
	fmacfw_8800d80_h_u02_ipc.bin \
	fmacfw_8800d80_u02.bin \
	fmacfw_8800d80_u02_ipc.bin \
	fmacfwbt_8800d80_h_u02.bin \
	fmacfwbt_8800d80_u02.bin \
	fw_adid_8800d80_u02.bin \
	fw_patch_8800d80_u02.bin \
	fw_patch_8800d80_u02_ext0.bin \
	fw_patch_8800d80_u02_ext1.bin \
	fw_patch_8800d80_u04.bin \
	fw_patch_table_8800d80_u02.bin \
	fw_patch_table_8800d80_u04.bin \
	lmacfw_rf_8800d80_u02.bin

AIC8800_FW_FILES_aic8800D80_MINI = \
	aic_userconfig_8800d80.txt \
	fmacfw_8800d80_h_u02.bin \
	fw_adid_8800d80_u02.bin \
	fw_patch_8800d80_u02.bin \
	fw_patch_8800d80_u02_ext0.bin \
	fw_patch_8800d80_u02_ext1.bin \
	fw_patch_table_8800d80_u02.bin

AIC8800_FW_FILES_aic8800D80N = \
	aic_powerlimit_8800d80n.txt \
	aic_userconfig_8800d80n.txt \
	fmacfw_btusb_8800d80n_u02.bin \
	fmacfw_calib_8800d80n_u02.bin \
	fmacfw_calib_8800d80n_u02c.bin \
	fmacfw_cinit_8800d80n_u02.bin \
	fmacfw_cinit_8800d80n_u02c.bin \
	fmacfw_patch_8800d80n_u02.bin \
	fmacfw_patch_8800d80n_u02c.bin \
	fmacfw_patch_tbl_8800d80n_u02.bin \
	fmacfw_patch_tbl_8800d80n_u02c.bin \
	fw_adid_8800d80n_u02.bin \
	fw_adid_8800d80n_u02c.bin \
	fw_patch_8800d80n_rf_u02.bin \
	fw_patch_8800d80n_rf_u02_ext0.bin \
	fw_patch_8800d80n_rf_u02c.bin \
	fw_patch_8800d80n_rf_u02c_ext0.bin \
	fw_patch_8800d80n_u02.bin \
	fw_patch_8800d80n_u02_ext0.bin \
	fw_patch_8800d80n_u02c.bin \
	fw_patch_8800d80n_u02c_ext0.bin \
	fw_patch_table_8800d80n_rf_u02.bin \
	fw_patch_table_8800d80n_rf_u02c.bin \
	fw_patch_table_8800d80n_u02.bin \
	fw_patch_table_8800d80n_u02c.bin \
	lmacfw_rf_8800d80n.bin

AIC8800_FW_FILES_aic8800D80X2 = \
	aic_powerlimit_8800d80x2.txt \
	aic_userconfig_8800d80x2.txt \
	fmacfw_8800d80x2.bin \
	fw_adid_8800d80x2_u05.bin \
	fw_patch_8800d80x2_u05.bin \
	fw_patch_8800d80x2_u05_ext0.bin \
	fw_patch_8800d80x2_u05_ext1.bin \
	fw_patch_table_8800d80x2_u05.bin \
	lmacfw_rf_8800d80x2.bin

AIC8800_FW_FILES_aic8800DC = \
	aic_powerlimit_8800dc.txt \
	aic_powerlimit_8800dw.txt \
	aic_userconfig_8800dc.txt \
	aic_userconfig_8800dw.txt \
	fmacfw_calib_8800dc_hbt_u02.bin \
	fmacfw_calib_8800dc_h_u02.bin \
	fmacfw_calib_8800dc_u02.bin \
	fmacfw_patch_8800dc_hbt_u02.bin \
	fmacfw_patch_8800dc_h_u02.bin \
	fmacfw_patch_8800dc_ipc_u02.bin \
	fmacfw_patch_8800dc_u02.bin \
	fmacfw_patch_tbl_8800dc_hbt_u02.bin \
	fmacfw_patch_tbl_8800dc_h_u02.bin \
	fmacfw_patch_tbl_8800dc_ipc_u02.bin \
	fmacfw_patch_tbl_8800dc_u02.bin \
	fw_adid_8800dc_u02.bin \
	fw_adid_8800dc_u02h.bin \
	fw_patch_8800dc_u02.bin \
	fw_patch_8800dc_u02_ext0.bin \
	fw_patch_8800dc_u02h.bin \
	fw_patch_table_8800dc_u02.bin \
	fw_patch_table_8800dc_u02h.bin \
	lmacfw_rf_8800dc.bin

# collect firmware files for all enabled chip variants
AIC8800_FW_KERNEL_FILES = \
	$(if $(AIC8800_FW_ID_AIC8800),$(AIC8800_FW_FILES_aic8800)) \
	$(if $(AIC8800_FW_ID_AIC8800D80),$(AIC8800_FW_FILES_aic8800D80)) \
	$(if $(AIC8800_FW_ID_AIC8800D80_MINI),$(AIC8800_FW_FILES_aic8800D80_MINI)) \
	$(if $(AIC8800_FW_ID_AIC8800D80N),$(AIC8800_FW_FILES_aic8800D80N)) \
	$(if $(AIC8800_FW_ID_AIC8800D80X2),$(AIC8800_FW_FILES_aic8800D80X2)) \
	$(if $(AIC8800_FW_ID_AIC8800D80DC),$(AIC8800_FW_FILES_aic8800DC))

AIC8800_FW_LINUX_CONFIG = $(LINUX_DIR)/.config

ifeq ($(BR2_ROOTFS_MERGED_USR),y)
AIC8800_FW_TARGET_LINK_PREFIX = ../../../etc/firmware
else
AIC8800_FW_TARGET_LINK_PREFIX = ../../etc/firmware
endif

# Classify the normalized Kernel configuration. Callers must set $$config.
define AIC8800_FW_CLASSIFY_LINUX_CONFIG
	aic8800_fw_read_symbol() { \
		if grep -Fqx "$$1=y" "$$config"; then \
			printf '%s\n' y; \
		elif grep -Fqx "$$1=m" "$$config"; then \
			printf '%s\n' m; \
		else \
			printf '%s\n' n; \
		fi; \
	}; \
	bsp=$$(aic8800_fw_read_symbol CONFIG_AIC_SDIO_WLAN_SUPPORT); \
	fdrv=$$(aic8800_fw_read_symbol CONFIG_AIC8800_SDIO_WLAN_SUPPORT); \
	btlpm=$$(aic8800_fw_read_symbol CONFIG_AIC8800_BTLPM_SUPPORT); \
	case "$$bsp:$$fdrv:$$btlpm" in \
	y:y:y|y:y:n|y:n:y) aic8800_fw_mode=builtin ;; \
	m:m:m|m:m:n|m:n:m) aic8800_fw_mode=module ;; \
	n:n:n) aic8800_fw_mode=none ;; \
	*) \
		echo "ERROR: unsupported AIC8800 Kernel configuration:" >&2; \
		echo "  BSP=$$bsp FDRV=$$fdrv BTLPM=$$btlpm" >&2; \
		exit 1 \
		;; \
	esac;
endef

define AIC8800_FW_LINUX_CONFIG_FIXUPS
	$(Q)set -e; \
	config="$(call KCONFIG_DOT_CONFIG)"; \
	$(AIC8800_FW_CLASSIFY_LINUX_CONFIG) \
	if test "$$aic8800_fw_mode" = builtin; then \
		extra_firmware="$(strip $(AIC8800_FW_KERNEL_FILES))"; \
	else \
		extra_firmware=; \
	fi; \
	$(SED) '/^CONFIG_EXTRA_FIRMWARE=/d' "$$config"; \
	printf 'CONFIG_EXTRA_FIRMWARE="%s"\n' "$$extra_firmware" >> "$$config"
endef

define AIC8800_FW_VALIDATE_FINAL_LINUX_CONFIG
	$(Q)set -e; \
	config="$(AIC8800_FW_LINUX_CONFIG)"; \
	if ! test -f "$$config"; then \
		echo "ERROR: AIC8800 Kernel configuration not found: $$config" >&2; \
		exit 1; \
	fi; \
	$(AIC8800_FW_CLASSIFY_LINUX_CONFIG) \
	actual=$$(sed -n 's/^CONFIG_EXTRA_FIRMWARE="\(.*\)"$$/\1/p' "$$config"); \
	expected=; \
	if test "$$aic8800_fw_mode" = builtin; then \
		expected="$(strip $(AIC8800_FW_KERNEL_FILES))"; \
	fi; \
	if test "$$actual" != "$$expected"; then \
		echo "ERROR: invalid CONFIG_EXTRA_FIRMWARE for AIC8800 $$aic8800_fw_mode mode" >&2; \
		echo "  expected: \"$$expected\"" >&2; \
		echo "  actual:   \"$$actual\"" >&2; \
		exit 1; \
	fi
endef

ifneq ($(strip $(AIC8800_FW_KERNEL_FILES)),)
define AIC8800_FW_VALIDATE_KERNEL_STAGING_FILES
	$(Q)set -e; \
	for firmware in $(AIC8800_FW_KERNEL_FILES); do \
		path="$(STAGING_DIR)/etc/firmware/$$firmware"; \
		if ! test -s "$$path"; then \
			echo "ERROR: AIC8800 firmware is missing or empty: $$path" >&2; \
			exit 1; \
		fi; \
	done
	$(Q)touch $(addprefix $(STAGING_DIR)/etc/firmware/,$(AIC8800_FW_KERNEL_FILES))
endef
AIC8800_FW_POST_INSTALL_STAGING_HOOKS += AIC8800_FW_VALIDATE_KERNEL_STAGING_FILES

ifeq ($(BR2_LINUX_KERNEL),y)
define AIC8800_FW_APPLY_TARGET_POLICY
	$(Q)set -e; \
	config="$(AIC8800_FW_LINUX_CONFIG)"; \
	$(AIC8800_FW_CLASSIFY_LINUX_CONFIG) \
	case "$$aic8800_fw_mode" in \
	builtin) \
		$(RM) $(addprefix $(TARGET_DIR)/etc/firmware/,$(AIC8800_FW_KERNEL_FILES)); \
		$(RM) $(addprefix $(TARGET_DIR)/lib/firmware/,$(AIC8800_FW_KERNEL_FILES)); \
		;; \
	module) \
		mkdir -p "$(TARGET_DIR)/lib/firmware"; \
		for firmware in $(AIC8800_FW_KERNEL_FILES); do \
			target="$(TARGET_DIR)/etc/firmware/$$firmware"; \
			link="$(TARGET_DIR)/lib/firmware/$$firmware"; \
			if ! test -s "$$target"; then \
				echo "ERROR: AIC8800 target firmware is missing or empty: $$target" >&2; \
				exit 1; \
			fi; \
			ln -snf "$(AIC8800_FW_TARGET_LINK_PREFIX)/$$firmware" "$$link"; \
		done; \
		;; \
	esac
endef
AIC8800_FW_POST_INSTALL_TARGET_HOOKS += AIC8800_FW_APPLY_TARGET_POLICY
endif
endif # non-empty AIC8800_FW_KERNEL_FILES

AIC8800_FW_CONF_OPTS += \
	-DCMAKE_INSTALL_PREFIX=/etc/firmware \
	-DAIC8800_FW_ID_AIC8800=$(if $(AIC8800_FW_ID_AIC8800),ON,OFF) \
	-DAIC8800_FW_ID_AIC8800D80=$(if $(AIC8800_FW_ID_AIC8800D80),ON,OFF) \
	-DAIC8800_FW_ID_AIC8800D80_MINI=$(if $(AIC8800_FW_ID_AIC8800D80_MINI),ON,OFF) \
	-DAIC8800_FW_ID_AIC8800D80N=$(if $(AIC8800_FW_ID_AIC8800D80N),ON,OFF) \
	-DAIC8800_FW_ID_AIC8800D80X2=$(if $(AIC8800_FW_ID_AIC8800D80X2),ON,OFF) \
	-DAIC8800_FW_ID_AIC8800D80DC=$(if $(AIC8800_FW_ID_AIC8800D80DC),ON,OFF)

$(eval $(cmake-package))

ifeq ($(BR2_PACKAGE_AIC8800_FW)$(BR2_LINUX_KERNEL),yy)
LINUX_POST_CONFIGURE_HOOKS += AIC8800_FW_VALIDATE_FINAL_LINUX_CONFIG
LINUX_MAKE_FLAGS += CONFIG_EXTRA_FIRMWARE_DIR=$(STAGING_DIR)/etc/firmware

# Kbuild consumes staging firmware; Rootfs policy consumes final Kernel config.
$(LINUX_TARGET_BUILD): $(AIC8800_FW_TARGET_INSTALL_STAGING)
$(AIC8800_FW_TARGET_INSTALL_TARGET): $(LINUX_TARGET_CONFIGURE)
endif
