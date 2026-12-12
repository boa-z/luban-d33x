################################################################################
#
# qt5-plugins -- AIC plugins for Qt5 (aicdisplay QPA + aicimage imageformats)
#
# Built out-of-tree against the Qt installed in the staging sysroot, so the
# Qt version in use qt5 is picked up automatically.
#
################################################################################

QT5_PLUGINS_ENABLE_TARBALL = NO
QT5_PLUGINS_ENABLE_PATCH = NO
QT5_PLUGINS_SUPPORTS_OUT_SOURCE_BUILD = YES

QT5_PLUGINS_DEPENDENCIES = aic-mpp
QT5_PLUGINS_DEPENDENCIES += $(if $(BR2_PACKAGE_QT5_X),qt5.15,$(if $(BR2_PACKAGE_QT5_7),qt5.7))

QT5_PLUGINS_QMAKE = $(TARGET_MAKE_ENV) PKG_CONFIG="$(PKG_CONFIG_HOST_BINARY)" \
	$(HOST_DIR)/bin/qmake -spec devices/linux-buildroot-g++

ifeq ($(BR2_PACKAGE_QT5_PLUGINS_BACKEND_FB),y)
QT5_PLUGINS_DISPLAY_BACKEND = fb
else ifeq ($(BR2_PACKAGE_QT5_PLUGINS_BACKEND_MPP_DISP),y)
QT5_PLUGINS_DISPLAY_BACKEND = mpp_disp
else
QT5_PLUGINS_DISPLAY_BACKEND = drm
endif

ifeq ($(BR2_PACKAGE_QT5_PLUGINS_AICDISPLAY),y)
ifeq ($(BR2_PACKAGE_QT5_PLUGINS_AICDISPLAY_ENGINE_ARTVG),y)
QT5_PLUGINS_ARTVG = 1
else ifeq ($(BR2_PACKAGE_QT5_PLUGINS_AICDISPLAY_ENGINE_GE2D),y)
QT5_PLUGINS_GE2D = 1
endif
define QT5_PLUGINS_BUILD_AICDISPLAY
	mkdir -p $(@D)/aicdisplay
	# qmake may have switched Qt versions since the
	# last build; stale .o files from the other version would be linked
	# against the wrong Qt. Always rebuild from clean objects.
	rm -f $(@D)/aicdisplay/*.o $(@D)/aicdisplay/*.moc $(@D)/aicdisplay/libqaicdisplay.so
	cd $(@D)/aicdisplay && $(QT5_PLUGINS_QMAKE) \
		AIC_DISPLAY_BACKEND=$(QT5_PLUGINS_DISPLAY_BACKEND) \
		AIC_DISPLAY_ARTVG=$(QT5_PLUGINS_ARTVG) \
		AIC_DISPLAY_GE2D=$(QT5_PLUGINS_GE2D) \
		$(QT5_PLUGINS_SRCDIR)/aicdisplay/aicdisplay.pro SDK_BUILD=1 && \
		$(TARGET_MAKE_ENV) $(MAKE)
endef
define QT5_PLUGINS_INSTALL_AICDISPLAY
	$(INSTALL) -D -m 0755 $(@D)/aicdisplay/libqaicdisplay.so \
		$(TARGET_DIR)/usr/lib/qt/plugins/platforms/libqaicdisplay.so
	$(INSTALL) -D -m 0644 $(QT5_PLUGINS_SRCDIR)/aicdisplay/aicdisplay.json \
		$(TARGET_DIR)/usr/lib/qt/plugins/platforms/aicdisplay.json
endef
endif

ifeq ($(BR2_PACKAGE_QT5_PLUGINS_AICIMAGE),y)
# The GE2D CSC path in aicimagehandler.cpp needs the aic-mpp GE
# library; the macro also gates the -lmpp_ge link in aicimage.pro.
ifeq ($(BR2_PACKAGE_AIC_MPP_GE),y)
QT5_PLUGINS_MPP_GE = 1
endif
define QT5_PLUGINS_BUILD_AICIMAGE
	mkdir -p $(@D)/aicimage
	# Same as aicdisplay above: drop stale objects when the Qt version changed.
	rm -f $(@D)/aicimage/*.o $(@D)/aicimage/*.moc $(@D)/aicimage/libqaicimage.so
	cd $(@D)/aicimage && $(QT5_PLUGINS_QMAKE) \
		AIC_MPP_GE=$(QT5_PLUGINS_MPP_GE) \
		$(QT5_PLUGINS_SRCDIR)/aicimage/aicimage.pro SDK_BUILD=1 && \
		$(TARGET_MAKE_ENV) $(MAKE)
endef
define QT5_PLUGINS_INSTALL_AICIMAGE
	$(INSTALL) -D -m 0755 $(@D)/aicimage/libqaicimage.so \
		$(TARGET_DIR)/usr/lib/qt/plugins/imageformats/libqaicimage.so
	$(INSTALL) -D -m 0644 $(QT5_PLUGINS_SRCDIR)/aicimage/aicimage.json \
		$(TARGET_DIR)/usr/lib/qt/plugins/imageformats/aicimage.json
endef
endif

define QT5_PLUGINS_BUILD_CMDS
	$(QT5_PLUGINS_BUILD_AICDISPLAY)
	$(QT5_PLUGINS_BUILD_AICIMAGE)
endef

define QT5_PLUGINS_INSTALL_TARGET_CMDS
	$(QT5_PLUGINS_INSTALL_AICDISPLAY)
	$(QT5_PLUGINS_INSTALL_AICIMAGE)
endef

$(eval $(generic-package))
