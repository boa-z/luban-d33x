################################################################################
#
# libmtp
#
################################################################################

LIBMTP_VERSION = 1.1.22
LIBMTP_SOURCE = libmtp-$(LIBMTP_VERSION).tar.gz
LIBMTP_SITE = https://sourceforge.net/projects/libmtp/files/libmtp/$(LIBMTP_VERSION)
LIBMTP_SHA256 = c3fcf411aea9cb9643590cbc9df99fa5fe30adcac695024442973d76fa5f87bc
LIBMTP_LICENSE = LGPL-2.1+
LIBMTP_LICENSE_FILES = COPYING
LIBMTP_INSTALL_STAGING = YES
LIBMTP_DEPENDENCIES = host-pkgconf libusb

# libmtp's build runs util/mtp-hotplug (a *target* binary) on the host to
# generate udev/hwdb/usermap data, which fails with "Exec format error" in
# a cross build. Those files are optional, so drop them from the generated
# Makefile after configure. The previously referenced hook name was never
# defined, which made the old PRE_CONFIGURE_HOOKS line a no-op.
define LIBMTP_REMOVE_HOTPLUG_INSTALL
	$(SED) 's/^udevrules_DATA *=.*/udevrules_DATA =/' \
		-e 's/^hwdb_DATA *=.*/hwdb_DATA =/' \
		-e 's/^noinst_DATA *=.*/noinst_DATA =/' \
		$(@D)/Makefile
endef
LIBMTP_POST_CONFIGURE_HOOKS += LIBMTP_REMOVE_HOTPLUG_INSTALL

$(eval $(autotools-package))