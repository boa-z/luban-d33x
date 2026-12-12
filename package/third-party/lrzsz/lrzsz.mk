################################################################################
#
# lrzsz
#
################################################################################

LRZSZ_VERSION = 0.12.20
LRZSZ_SITE = http://www.ohse.de/uwe/releases
LRZSZ_CONF_OPTS = --disable-timesync
LRZSZ_LICENSE = GPL-2.0+
LRZSZ_LICENSE_FILES = COPYING
LRZSZ_DEPENDENCIES = $(TARGET_NLS_DEPENDENCIES)
# gcc >= 14 (-std=gnu23) rejects lrzsz's pre-C99 configure test
LRZSZ_STD_GNU89 = $(if $(BR2_TOOLCHAIN_GCC_AT_LEAST_14),-std=gnu89,)
LRZSZ_CONF_ENV = LIBS=$(TARGET_NLS_LIBS) \
	CFLAGS="$(TARGET_CFLAGS) $(LRZSZ_STD_GNU89)"

define LRZSZ_POST_CONFIGURE_HOOKS
	$(SED) "s/-lnsl//;" $(@D)/src/Makefile
	$(SED) "s~\(#define ENABLE_SYSLOG.*\)~/* \1 */~;" $(@D)/config.h
endef

define LRZSZ_BUILD_HOOKS
	$(TARGET_MAKE_ENV) $(MAKE) CROSS_COMPILE="$(TARGET_CROSS)" prefix="$(TARGET_DIR)" -C $(@D)
endef

define LRZSZ_INSTALL_TARGET_CMDS
	$(INSTALL) -m 0755 -D $(@D)/src/lrz $(TARGET_DIR)/usr/bin/rz
	$(INSTALL) -m 0755 -D $(@D)/src/lsz $(TARGET_DIR)/usr/bin/sz
	ln -sf rz $(TARGET_DIR)/usr/bin/lrz
	ln -sf sz $(TARGET_DIR)/usr/bin/lsz
	ln -sf rz $(TARGET_DIR)/usr/bin/rb
	ln -sf sz $(TARGET_DIR)/usr/bin/sb
	ln -sf rz $(TARGET_DIR)/usr/bin/rx
	ln -sf sz $(TARGET_DIR)/usr/bin/sx
endef

$(eval $(autotools-package))
