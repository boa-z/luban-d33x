################################################################################
#
# libkcapi
#
################################################################################

LIBKCAPI_VERSION = 1.4.0
LIBKCAPI_SOURCE = libkcapi-$(LIBKCAPI_VERSION).tar.xz
LIBKCAPI_SITE = http://www.chronox.de/libkcapi
LIBKCAPI_AUTORECONF = YES
LIBKCAPI_INSTALL_STAGING = YES
LIBKCAPI_USE_PREBUILT_TARBALL = NO
LIBKCAPI_GEN_PREBUILT_TARBALL = NO
LIBKCAPI_LICENSE = BSD-3-Clause (library), BSD-3-Clause or GPL-2.0 (programs)
LIBKCAPI_LICENSE_FILES = COPYING COPYING.gplv2 COPYING.bsd
LIBKCAPI_CONF_ENV = \
	ac_cv_path_DB2PDF="" \
	ac_cv_path_DB2PS="" \
	ac_cv_path_XMLTO=""
# While cross compiling, configure looks for an unprefixed "mt" (the Windows
# manifest tool) and then warns "using cross tools not prefixed with host
# triplet".  libtool disables that tool on Linux anyway -- the generated
# libtool script sets MANIFEST_TOOL to ":" -- so pin the same value and skip
# the search.  Without this the warning shows up whenever the host happens to
# have /usr/bin/mt installed, which makes the build warning count depend on
# the build machine.
LIBKCAPI_CONF_ENV += MANIFEST_TOOL=:
LIBKCAPI_CONF_OPTS = --disable-werror
LIBKCAPI_MAKE_OPTS = CPPFLAGS="$(TARGET_CPPFLAGS)"

# libtool comments on every DESTDIR install that the libraries are not in their
# final location ("remember to run 'libtool --finish /usr/lib'", and, for each
# installed wrapper script, "'libkcapi.la' has not been installed in
# '/usr/lib'").  Installing into the staging/target tree is exactly what a
# cross build is supposed to do, so this is noise.  -Wnone silences libtool's
# own warnings only: errors are still reported.
# The install options below mirror the autotools-package defaults.
LIBKCAPI_LIBTOOLFLAGS = LIBTOOLFLAGS=-Wnone
LIBKCAPI_INSTALL_STAGING_OPTS = DESTDIR=$(STAGING_DIR) $(LIBKCAPI_LIBTOOLFLAGS) install
LIBKCAPI_INSTALL_TARGET_OPTS = DESTDIR=$(TARGET_DIR) $(LIBKCAPI_LIBTOOLFLAGS) install

# libkcapi's own build is noisy, and it has to be built from source here (see
# LIBKCAPI_USE_PREBUILT_TARBALL above).  Quieting it down with patch files does
# not work in this SDK once the package has been built in a workspace: the
# .stamp_patched marker in the source directory makes the patch step skip, and
# the marker does not record which patches were applied, so a patch file added
# later is silently ignored.  Do the edits here instead -- this runs before
# AUTORECONF_HOOK, which regenerates configure and the Makefiles.  Both edits
# are guarded, so running them again is harmless.
#
#  * configure.ac: declare the generic options the SDK passes to every package
#    (autoconf reports any option it does not know) and drop the "<tool> not
#    installed" notices, which only matter when building the optional
#    documentation and static-analysis targets.
#  * Makefile.am: link the build-host tool docproc through automake's
#    per-target _LINK variable.  The hand written rule it replaces described
#    the target automake already generates a rule for, so every make run
#    reported an overriding recipe.
define LIBKCAPI_QUIET_BUILD
	@$(call MESSAGE,"Quieting known build noise")
	$(Q)$(SED) '/AC_MSG_WARN(\[.*not installed\])/d' \
		$($(PKG)_SRCDIR)/configure.ac
	$(Q)if ! grep -q 'gtk-doc' $($(PKG)_SRCDIR)/configure.ac; then \
		$(SED) 's@^AM_CONDITIONAL(\[ENABLE_WERROR\].*@&\nAC_ARG_ENABLE([gtk-doc])\nAC_ARG_ENABLE([gtk-doc-html])\nAC_ARG_ENABLE([doc])\nAC_ARG_ENABLE([docs])\nAC_ARG_ENABLE([documentation])\nAC_ARG_ENABLE([ipv6])\nAC_ARG_ENABLE([nls])\nAC_ARG_WITH([xmlto])\nAC_ARG_WITH([fop])@' \
			$($(PKG)_SRCDIR)/configure.ac; \
	fi
	$(Q)if ! grep -q '^lib_doc_bin_docproc_LINK' $($(PKG)_SRCDIR)/Makefile.am; then \
		$(SED) '/^lib\/doc\/bin\/docproc$${EXEEXT}:/{N;d}' \
			$($(PKG)_SRCDIR)/Makefile.am; \
		$(SED) 's#^%.xml: %.tmpl#lib_doc_bin_docproc_LINK = $$(CC_FOR_BUILD) $$(COMMON_CPPFLAGS) $$(CPPFLAGS_FOR_BUILD) $$(CFLAGS_FOR_BUILD) -o $$@\n\n%.xml: %.tmpl#' \
			$($(PKG)_SRCDIR)/Makefile.am; \
	fi
endef
LIBKCAPI_PRE_CONFIGURE_HOOKS += LIBKCAPI_QUIET_BUILD

ifeq ($(BR2_PACKAGE_LIBKCAPI_ASYM),y)
LIBKCAPI_CONF_OPTS += --enable-lib-asym
else
LIBKCAPI_CONF_OPTS += --disable-lib-asym
endif

ifeq ($(BR2_PACKAGE_LIBKCAPI_DGSTAPP),y)
LIBKCAPI_CONF_OPTS += --enable-kcapi-dgstapp
else
LIBKCAPI_CONF_OPTS += --disable-kcapi-dgstapp
endif

ifeq ($(BR2_PACKAGE_LIBKCAPI_ENCAPP),y)
LIBKCAPI_CONF_OPTS += --enable-kcapi-encapp
else
LIBKCAPI_CONF_OPTS += --disable-kcapi-encapp
endif

ifeq ($(BR2_PACKAGE_LIBKCAPI_HASHER),y)
LIBKCAPI_CONF_OPTS += --enable-kcapi-hasher
else
LIBKCAPI_CONF_OPTS += --disable-kcapi-hasher
endif

ifeq ($(BR2_PACKAGE_LIBKCAPI_KPP),y)
LIBKCAPI_CONF_OPTS += --enable-lib-kpp
else
LIBKCAPI_CONF_OPTS += --disable-lib-kpp
endif

ifeq ($(BR2_PACKAGE_LIBKCAPI_RNGAPP),y)
LIBKCAPI_CONF_OPTS += --enable-kcapi-rngapp
else
LIBKCAPI_CONF_OPTS += --disable-kcapi-rngapp
endif

ifeq ($(BR2_PACKAGE_LIBKCAPI_SPEED),y)
LIBKCAPI_CONF_OPTS += --enable-kcapi-speed
else
LIBKCAPI_CONF_OPTS += --disable-kcapi-speed
endif

ifeq ($(BR2_PACKAGE_LIBKCAPI_TEST),y)
LIBKCAPI_CONF_OPTS += --enable-kcapi-test
else
LIBKCAPI_CONF_OPTS += --disable-kcapi-test
endif

$(eval $(autotools-package))
