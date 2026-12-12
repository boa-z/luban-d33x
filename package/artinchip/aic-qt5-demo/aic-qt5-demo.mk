################################################################################
#
# aic-qt5-demo
#
# Qt5 showcase application for aic1611.
#
################################################################################

AIC_QT5_DEMO_VERSION =
AIC_QT5_DEMO_ENABLE_TARBALL = NO
AIC_QT5_DEMO_ENABLE_PATCH = NO

AIC_QT5_DEMO_DEPENDENCIES = \
	$(if $(BR2_PACKAGE_QT5_X),qt5.15,$(if $(BR2_PACKAGE_QT5_7),qt5.7)) \
	qt5-plugins aic-mpp wifi_http_config

AIC_QT5_DEMO_CONF_OPTS += \
	-DCMAKE_CXX_STANDARD=17 \
	-DCMAKE_CXX_STANDARD_REQUIRED=ON \
	-DCMAKE_AUTOMOC=ON

define AIC_QT5_DEMO_INSTALL_INIT_SYSV
	$(INSTALL) -D -m 0755 $(AIC_QT5_DEMO_PKGDIR)/S01aicqt5demo \
		$(TARGET_DIR)/etc/init.d/S01aicqt5demo
endef

$(eval $(cmake-package))
