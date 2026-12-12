LVGL_UI_VERSION =
LVGL_UI_ENABLE_TARBALL = NO
LVGL_UI_ENABLE_PATCH = NO
LVGL_UI_INSTALL_STAGING = YES

LVGL_UI_DEPENDENCIES += aic-mpp
ifeq (${BR2_PACKAGE_TSLIB},y)
LVGL_UI_DEPENDENCIES += tslib
endif
ifeq (${BR2_PACKAGE_LIBDRM},y)
LVGL_UI_DEPENDENCIES += libdrm
endif
LVGL_UI_CONF_OPTS += -DCMAKE_INSTALL_PREFIX=/usr/local
ifeq ($(BR2_TEST_LVGL_USE_RTP),y)
LVGL_UI_CONF_OPTS += -DUSE_RTP_TSLIB=yes
else
LVGL_UI_CONF_OPTS += -DUSE_RTP_TSLIB=no
endif

ifeq ($(BR2_LVGL_FB_DMA_NONCOHERENT),y)
LVGL_UI_CONF_OPTS += -DUSE_CACHE_FRAMEBUFFER=yes
else
LVGL_UI_CONF_OPTS += -DUSE_CACHE_FRAMEBUFFER=no
endif

ifeq ($(BR2_LVGL_DISPLAY_ROTATE_EN),y)
LVGL_UI_CONF_OPTS += -DLV_DISPLAY_ROTATE_EN=yes
else
LVGL_UI_CONF_OPTS += -DLV_DISPLAY_ROTATE_EN=no
endif

ifeq ($(BR2_LVGL_V_8),y)
LVGL_UI_CONF_OPTS += -DLVGL_V_8=yes
else
LVGL_UI_CONF_OPTS += -DLVGL_V_8=no
endif

ifeq ($(BR2_LVGL_V_9_1),y)
LVGL_UI_CONF_OPTS += -DLVGL_V_9=yes -DLVGL_V_9_1=yes
else
LVGL_UI_CONF_OPTS += -DLVGL_V_9=no
endif

ifeq ($(BR2_LVGL_V_9_6),y)
LVGL_UI_CONF_OPTS += -DLVGL_V_9_6=yes
endif

ifeq ($(BR2_LVGL_THORVG),y)
LVGL_UI_CONF_OPTS += -DLVGL_THORVG=yes
else
LVGL_UI_CONF_OPTS += -DLVGL_THORVG=no
endif

ifeq ($(BR2_LVGL_LOTTIE),y)
LVGL_UI_CONF_OPTS += -DLVGL_LOTTIE=yes
else
LVGL_UI_CONF_OPTS += -DLVGL_LOTTIE=no
endif

LVGL_UI_DEMO_NAME = $(call qstrip,$(BR2_LVGL_DEMO_NAME))
LVGL_UI_CONF_OPTS += -DLVGL_DEMO_NAME="$(LVGL_UI_DEMO_NAME)"

ifeq ($(BR2_LVGL_FBDEV),y)
LVGL_UI_CONF_OPTS += -DLVGL_FBDEV=yes
else
LVGL_UI_CONF_OPTS += -DLVGL_FBDEV=no
endif

ifeq ($(BR2_LVGL_DRM),y)
LVGL_UI_CONF_OPTS += -DLVGL_DRM=yes
else ifeq ($(BR2_LVGL_MPP_DISP),y)
LVGL_UI_CONF_OPTS += -DLVGL_DRM=yes -DDRM_BACKEND=mpp_disp
else
LVGL_UI_CONF_OPTS += -DLVGL_DRM=no
endif

ifeq ($(BR2_LVGL_ROTATE_0),y)
LVGL_UI_CONF_OPTS += -DLV_ROTATE_DEGREE_0=yes
else
LVGL_UI_CONF_OPTS += -DLV_ROTATE_DEGREE_0=no
endif

ifeq ($(BR2_LVGL_ROTATE_90),y)
LVGL_UI_CONF_OPTS += -DLV_ROTATE_DEGREE_90=yes
else
LVGL_UI_CONF_OPTS += -DLV_ROTATE_DEGREE_90=no
endif

ifeq ($(BR2_LVGL_ROTATE_180),y)
LVGL_UI_CONF_OPTS += -DLV_ROTATE_DEGREE_180=yes
else
LVGL_UI_CONF_OPTS += -DLV_ROTATE_DEGREE_180=no
endif

ifeq ($(BR2_LVGL_ROTATE_270),y)
LVGL_UI_CONF_OPTS += -DLV_ROTATE_DEGREE_270=yes
else
LVGL_UI_CONF_OPTS += -DLV_ROTATE_DEGREE_270=no
endif

ifeq ($(BR2_LVGL_UI_MULTI_DISPLAY),y)
LVGL_UI_CONF_OPTS += \
	-DLVGL_MULTI_DISPLAY=yes \
	-DLVGL_DISP0_LAYER=$(BR2_LVGL_UI_DISP0_LAYER) \
	-DLVGL_DISP1_LAYER=$(BR2_LVGL_UI_DISP1_LAYER)
endif

ifeq ($(BR2_PACKAGE_FREETYPE),y)
LVGL_UI_DEPENDENCIES += freetype
LVGL_UI_CONF_OPTS += -DUSE_FREETYPE=yes -DSTAGING_DIR=$(STAGING_DIR)
else
LVGL_UI_CONF_OPTS += -DUSE_FREETYPE=no
endif

ifeq ($(BR2_PACKAGE_AIC_MPP_RECORDER),y)
LVGL_UI_CONF_OPTS += -DUSE_RECORDER=yes -DSTAGING_DIR=$(STAGING_DIR)
else
LVGL_UI_CONF_OPTS += -DUSE_RECORDER=no
endif

LVGL_UI_CONF_OPTS += -DBUILD_DIR=$(BUILD_DIR)

ifeq ($(BR2_LVGL_V_8):$(BR2_PACKAGE_AIC_MEM),y:y)
LVGL_UI_DEPENDENCIES += aic-mem
LVGL_UI_CONF_OPTS += -DUSE_AIC_MEM=yes
endif

LVGL_INIT_SCRIPT = S00lvgl

ifeq ($(BR2_PACKAGE_AIC_MPP_DISP),y)
LVGL_INIT_SCRIPT = S05lvgl
endif

ifeq ($(BR2_TEST_LVGL_USE_RTP),y)
LVGL_UI_RTP_ENABLE = yes
else
LVGL_UI_RTP_ENABLE = no
endif

define LVGL_UI_POST_TARGET_INSTALL
	@$(call MESSAGE,"post target install")
	rm -f $(TARGET_DIR)/etc/init.d/S00lvgl \
		$(TARGET_DIR)/etc/init.d/S05lvgl \
		$(TARGET_DIR)/etc/init.d/S99lvgl
	$(INSTALL) -m 0755 -D package/artinchip/lvgl-ui/S00lvgl \
		$(TARGET_DIR)/etc/init.d/$(LVGL_INIT_SCRIPT)
	printf 'LVGL_RTP_ENABLE=%s\n' '$(LVGL_UI_RTP_ENABLE)' > $(TARGET_DIR)/etc/lvgl.conf
endef

LVGL_UI_POST_INSTALL_TARGET_HOOKS += LVGL_UI_POST_TARGET_INSTALL

# Do not leave the previous demo's assets behind in the target directory.
define LVGL_UI_CLEAN_DEMO_DATA
	rm -rf $(TARGET_DIR)/usr/local/share/lvgl_data
endef
LVGL_UI_PRE_INSTALL_TARGET_HOOKS += LVGL_UI_CLEAN_DEMO_DATA

# The init script only stamps the boot time when this marker exists.
ifeq ($(BR2_PACKAGE_LVGL_UI_BOOT_TIME),y)
define LVGL_UI_ENABLE_BOOT_TIME
	touch $(TARGET_DIR)/etc/lvgl_boot_time
endef
LVGL_UI_TARGET_FINALIZE_HOOKS += LVGL_UI_ENABLE_BOOT_TIME
endif

# Fast-boot init and the library blob it unpacks: opt-in per board.
ifeq ($(BR2_PACKAGE_LVGL_UI_FAST_INIT),y)
LVGL_UI_CONF_OPTS += -DLVGL_FAST_INIT=yes

LVGL_UI_BLOB_SCRIPT = $(TOPDIR)/package/artinchip/lvgl-ui/mklibs_blob.py
define LVGL_UI_BUILD_LIBS_BLOB
	$(HOST_DIR)/bin/python3 $(LVGL_UI_BLOB_SCRIPT) \
		$(TARGET_DIR) $(BINARIES_DIR)/libs.blob $(TARGET_CROSS)strip
endef
LVGL_UI_TARGET_FINALIZE_HOOKS += LVGL_UI_BUILD_LIBS_BLOB

define LVGL_UI_SET_FAST_INIT
	rm -f $(TARGET_DIR)/linuxrc
	ln -f $(TARGET_DIR)/usr/local/sbin/lvgl-fast-init $(TARGET_DIR)/linuxrc
endef
LVGL_UI_TARGET_FINALIZE_HOOKS += LVGL_UI_SET_FAST_INIT
else
LVGL_UI_CONF_OPTS += -DLVGL_FAST_INIT=no
endif

ifeq ($(BR2_PACKAGE_AIC_MPP_RECORDER),y)
define LVGL_UI_POST_TARGET_INSTALL_RECORDER
	mv $(TARGET_DIR)/etc/init.d/$(LVGL_INIT_SCRIPT) $(TARGET_DIR)/etc/init.d/S99lvgl
endef
LVGL_UI_POST_INSTALL_TARGET_HOOKS += LVGL_UI_POST_TARGET_INSTALL_RECORDER
endif

ifeq ($(BR2_PACKAGE_LVGL_UI), y)
$(eval $(cmake-package))

# Buildroot does not track .config changes for already-configured packages;
# re-run configure only when the selected demo changes.
LVGL_UI_DEMO_STAMP = $(BUILD_DIR)/lvgl-ui/.stamp_demo

.PHONY: lvgl-ui-demo-check
lvgl-ui-demo-check:

$(LVGL_UI_DEMO_STAMP): lvgl-ui-demo-check
	@mkdir -p $(@D)
	@if ! echo '$(LVGL_UI_DEMO_NAME)' | cmp -s - $@; then \
		echo '$(LVGL_UI_DEMO_NAME)' > $@; \
	fi

$(BUILD_DIR)/lvgl-ui/.stamp_configured: $(LVGL_UI_DEMO_STAMP)
endif
