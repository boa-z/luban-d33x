################################################################################
#
# wifi_http_config
#
################################################################################

WIFI_HTTP_CONFIG_VERSION =
WIFI_HTTP_CONFIG_ENABLE_TARBALL = NO
WIFI_HTTP_CONFIG_ENABLE_PATCH = NO
WIFI_HTTP_CONFIG_INSTALL_STAGING = YES

WIFI_HTTP_CONFIG_DEPENDENCIES += hostapd
WIFI_HTTP_CONFIG_DEPENDENCIES += wpa_supplicant

WIFI_HTTP_CONFIG_CONF_OPTS += -DCMAKE_INSTALL_PREFIX=/usr/local

# The static library and header are build-time only; keep them out of the
# rootfs image.
define WIFI_HTTP_CONFIG_REMOVE_DEV_FILES
	rm -f $(TARGET_DIR)/usr/local/lib/libwifi_http_config.a
	rm -f $(TARGET_DIR)/usr/local/include/wifi_http_config.h
endef
WIFI_HTTP_CONFIG_POST_INSTALL_TARGET_HOOKS += WIFI_HTTP_CONFIG_REMOVE_DEV_FILES

$(eval $(cmake-package))
