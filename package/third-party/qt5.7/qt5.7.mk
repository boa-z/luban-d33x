################################################################################
#
# qt5.7 -- Qt 5.7.1 (qtbase) for legacy ABI-locked applications
#
################################################################################

QT5_7_VERSION_MAJOR = 5.7
QT5_7_VERSION = $(QT5_7_VERSION_MAJOR).1
QT5_7_SITE = file://$(DL_DIR)/qt5.7
QT5_7_SOURCE = qt-everywhere-opensource-src-5.7.1.tar.xz

# Extract/patch/build entirely inside the build directory: the SDK
# release does not ship Qt sources in source/third-party.
QT5_7_ENABLE_TARBALL = YES
QT5_7_FORCE_BUILD_DIR = YES

QT5_7_DEPENDENCIES = host-pkgconf pcre2 zlib
QT5_7_INSTALL_STAGING = YES

define QT5_7_EXTRACT_CMDS
	# Idempotent: skip extraction if qtbase already exists
	if [ ! -f $(@D)/qtbase/configure ]; then \
		rm -rf $(@D); \
		mkdir -p $(@D); \
		xzcat $(DL_DIR)/qt5.7/$(QT5_7_SOURCE) | \
			tar --strip-components=1 -C $(@D) -xf - \
			'qt-everywhere-opensource-src-$(QT5_7_VERSION)/qtbase/'; \
	fi
endef

# A few comments:
#  * -no-pch to workaround the issue described at
#     http://comments.gmane.org/gmane.comp.lib.qt.devel/5933.
#  * -system-zlib because zlib is mandatory for Qt build, and we
#     want to use the Buildroot packaged zlib
#  * -qt-pcre because pcre is mandatory to build Qt, and we
#    want to use the one packaged in Buildroot
QT5_7_CONFIGURE_OPTS += \
	-optimized-qmake \
	-system-zlib \
	-qt-pcre \
	-no-pch \
	-shared

QT5_7_CFLAGS = $(TARGET_CFLAGS)
QT5_7_CXXFLAGS = $(TARGET_CXXFLAGS)

ifeq ($(BR2_TOOLCHAIN_HAS_GCC_BUG_90620),y)
QT5_7_CFLAGS += -O0
QT5_7_CXXFLAGS += -O0
endif

ifeq ($(BR2_X86_CPU_HAS_SSE2),)
QT5_7_CONFIGURE_OPTS += -no-sse2
else ifeq ($(BR2_X86_CPU_HAS_SSE3),)
QT5_7_CONFIGURE_OPTS += -no-sse3
else ifeq ($(BR2_X86_CPU_HAS_SSSE3),)
QT5_7_CONFIGURE_OPTS += -no-ssse3
else ifeq ($(BR2_X86_CPU_HAS_SSE4),)
QT5_7_CONFIGURE_OPTS += -no-sse4.1
else ifeq ($(BR2_X86_CPU_HAS_SSE42),)
QT5_7_CONFIGURE_OPTS += -no-sse4.2
else ifeq ($(BR2_X86_CPU_HAS_AVX),)
QT5_7_CONFIGURE_OPTS += -no-avx
else ifeq ($(BR2_X86_CPU_HAS_AVX2),)
QT5_7_CONFIGURE_OPTS += -no-avx2
else
# no buildroot BR2_X86_CPU_HAS_AVX512 option yet for qt configure
# option '-no-avx512'
endif

ifeq ($(BR2_PACKAGE_LIBDRM),y)
QT5_7_CONFIGURE_OPTS += -kms
QT5_7_DEPENDENCIES += libdrm
else
QT5_7_CONFIGURE_OPTS += -no-kms
endif

# Uses libgbm from mesa3d
ifeq ($(BR2_PACKAGE_MESA3D_OPENGL_EGL),y)
QT5_7_CONFIGURE_OPTS += -gbm
QT5_7_DEPENDENCIES += mesa3d
else ifeq ($(BR2_PACKAGE_GCNANO_BINARIES),y)
QT5_7_CONFIGURE_OPTS += -gbm
QT5_7_DEPENDENCIES += gcnano-binaries
else ifeq ($(BR2_PACKAGE_TI_SGX_UM),y)
QT5_7_CONFIGURE_OPTS += -gbm
QT5_7_DEPENDENCIES += ti-sgx-um
else ifeq ($(BR2_PACKAGE_IMX_GPU_VIV_OUTPUT_WL),y)
QT5_7_CONFIGURE_OPTS += -gbm
QT5_7_DEPENDENCIES += imx-gpu-viv
else
QT5_7_CONFIGURE_OPTS += -no-gbm
endif

ifeq ($(BR2_ENABLE_DEBUG),y)
QT5_7_CONFIGURE_OPTS += -debug
else
QT5_7_CONFIGURE_OPTS += -release
endif

QT5_7_CONFIGURE_OPTS += -opensource -confirm-license
QT5_7_LICENSE = GPL-2.0+ or LGPL-3.0, GPL-3.0 with exception(tools), GFDL-1.3 (docs)
QT5_7_LICENSE_FILES = LICENSE.GPL2 LICENSE.GPL3 LICENSE.GPL3-EXCEPT LICENSE.LGPLv3 LICENSE.FDL
ifeq ($(BR2_PACKAGE_QT5BASE_EXAMPLES),y)
QT5_7_LICENSE += , BSD-3-Clause (examples)
endif

QT5_7_CONFIG_FILE = $(call qstrip,$(BR2_PACKAGE_QT5BASE_CONFIG_FILE))

ifneq ($(QT5_7_CONFIG_FILE),)
QT5_7_CONFIGURE_OPTS += -qconfig buildroot
endif

ifeq ($(BR2_PACKAGE_HAS_UDEV),y)
QT5_7_DEPENDENCIES += udev
endif

ifeq ($(BR2_PACKAGE_CUPS), y)
QT5_7_DEPENDENCIES += cups
QT5_7_CONFIGURE_OPTS += -cups
else
QT5_7_CONFIGURE_OPTS += -no-cups
endif

ifeq ($(BR2_PACKAGE_QT5BASE_GUI),y)
QT5_7_CONFIGURE_OPTS += -gui -system-freetype
QT5_7_DEPENDENCIES += freetype
else
QT5_7_CONFIGURE_OPTS += -no-gui -no-freetype
endif

QT5_7_CONFIGURE_OPTS += $(if $(BR2_PACKAGE_QT5BASE_WIDGETS),-widgets,-no-widgets)
# We have to use --enable-linuxfb, otherwise Qt thinks that -linuxfb
# is to add a link against the "inuxfb" library.
QT5_7_CONFIGURE_OPTS += $(if $(BR2_PACKAGE_QT5BASE_LINUXFB),--enable-linuxfb,-no-linuxfb)
QT5_7_CONFIGURE_OPTS += $(if $(BR2_PACKAGE_QT5BASE_DIRECTFB),-directfb,-no-directfb)
QT5_7_DEPENDENCIES   += $(if $(BR2_PACKAGE_QT5BASE_DIRECTFB),directfb)

ifeq ($(BR2_PACKAGE_QT5BASE_XCB),y)
QT5_7_CONFIGURE_OPTS += -xcb
QT5_7_CONFIGURE_OPTS += -xkbcommon

QT5_7_DEPENDENCIES   += \
	libxcb \
	xcb-util-wm \
	xcb-util-image \
	xcb-util-keysyms \
	xcb-util-renderutil \
	xlib_libX11 \
	libxkbcommon
ifeq ($(BR2_PACKAGE_QT5BASE_WIDGETS),y)
QT5_7_DEPENDENCIES   += xlib_libXext
endif
else
QT5_7_CONFIGURE_OPTS += -no-xcb
endif

ifeq ($(BR2_PACKAGE_QT5BASE_OPENGL_DESKTOP),y)
QT5_7_CONFIGURE_OPTS += -opengl desktop
QT5_7_DEPENDENCIES   += libgl
else ifeq ($(BR2_PACKAGE_QT5BASE_OPENGL_ES2),y)
QT5_7_CONFIGURE_OPTS += -opengl es2
QT5_7_DEPENDENCIES   += libgles
else
QT5_7_CONFIGURE_OPTS += -no-opengl
endif

QT5_7_DEFAULT_QPA = $(call qstrip,$(BR2_PACKAGE_QT5BASE_DEFAULT_QPA))
QT5_7_CONFIGURE_OPTS += $(if $(QT5_7_DEFAULT_QPA),-qpa $(QT5_7_DEFAULT_QPA))

ifeq ($(BR2_PACKAGE_QT5BASE_EGLFS),y)
QT5_7_CONFIGURE_OPTS += -eglfs
QT5_7_DEPENDENCIES   += libegl
else
QT5_7_CONFIGURE_OPTS += -no-eglfs
endif

# Qt 5.7.1 only supports OpenSSL 1.0.x; the SDK ships OpenSSL 3.x whose
# opaque structs and removed macros do not compile against 5.7's ssl
# code. Force -no-openssl regardless of the system OpenSSL package.
QT5_7_CONFIGURE_OPTS += -no-openssl

# glibc's iconv() needs the gconv modules which the rootfs does not
# ship, so iconv_open() fails at runtime. Disable iconv by default
# (text falls back to Latin-1, no runtime warnings); when libiconv is
# enabled, link it instead -- -liconv precedes -lc so its symbols win.
QT5_7_CONFIGURE_OPTS += $(if $(BR2_PACKAGE_LIBICONV),-iconv -liconv,-no-iconv)
QT5_7_DEPENDENCIES   += $(if $(BR2_PACKAGE_LIBICONV),libiconv)

QT5_7_CONFIGURE_OPTS += $(if $(BR2_PACKAGE_QT5BASE_FONTCONFIG),-fontconfig,-no-fontconfig)
QT5_7_DEPENDENCIES   += $(if $(BR2_PACKAGE_QT5BASE_FONTCONFIG),fontconfig)
QT5_7_CONFIGURE_OPTS += $(if $(BR2_PACKAGE_QT5BASE_GIF),,-no-gif)
QT5_7_CONFIGURE_OPTS += $(if $(BR2_PACKAGE_QT5BASE_JPEG),-system-libjpeg,-no-libjpeg)
QT5_7_DEPENDENCIES   += $(if $(BR2_PACKAGE_QT5BASE_JPEG),jpeg)
QT5_7_CONFIGURE_OPTS += $(if $(BR2_PACKAGE_QT5BASE_PNG),-system-libpng,-no-libpng)
QT5_7_DEPENDENCIES   += $(if $(BR2_PACKAGE_QT5BASE_PNG),libpng)

QT5_7_CONFIGURE_OPTS += $(if $(BR2_PACKAGE_QT5BASE_DBUS),-dbus,-no-dbus)
QT5_7_DEPENDENCIES   += $(if $(BR2_PACKAGE_QT5BASE_DBUS),dbus)

QT5_7_CONFIGURE_OPTS += $(if $(BR2_PACKAGE_QT5BASE_TSLIB),-tslib,-no-tslib)
QT5_7_DEPENDENCIES   += $(if $(BR2_PACKAGE_QT5BASE_TSLIB),tslib)

QT5_7_CONFIGURE_OPTS += $(if $(BR2_PACKAGE_LIBGLIB2),-glib,-no-glib)
QT5_7_DEPENDENCIES   += $(if $(BR2_PACKAGE_LIBGLIB2),libglib2)

QT5_7_CONFIGURE_OPTS += $(if $(BR2_PACKAGE_QT5BASE_ICU),-icu,-no-icu)
QT5_7_DEPENDENCIES   += $(if $(BR2_PACKAGE_QT5BASE_ICU),icu)

# Qt5 SQL Plugins (same wiring as qt5.mk; 5.7 configure accepts the
# same -no-sql-/-plugin-sql- syntax)
ifeq ($(BR2_PACKAGE_QT5BASE_SQL),y)
ifeq ($(BR2_PACKAGE_QT5BASE_MYSQL),y)
QT5_7_CONFIGURE_OPTS += -plugin-sql-mysql -mysql_config $(STAGING_DIR)/usr/bin/mysql_config
QT5_7_DEPENDENCIES   += mysql
else
QT5_7_CONFIGURE_OPTS += -no-sql-mysql
endif

ifeq ($(BR2_PACKAGE_QT5BASE_PSQL),y)
QT5_7_CONFIGURE_OPTS += -plugin-sql-psql -psql_config $(STAGING_DIR)/usr/bin/pg_config
QT5_7_DEPENDENCIES   += postgresql
else
QT5_7_CONFIGURE_OPTS += -no-sql-psql
endif

QT5_7_CONFIGURE_OPTS += $(if $(BR2_PACKAGE_QT5BASE_SQLITE_QT),-plugin-sql-sqlite)
QT5_7_CONFIGURE_OPTS += $(if $(BR2_PACKAGE_QT5BASE_SQLITE_SYSTEM),-system-sqlite)
QT5_7_DEPENDENCIES   += $(if $(BR2_PACKAGE_QT5BASE_SQLITE_SYSTEM),sqlite)
QT5_7_CONFIGURE_OPTS += $(if $(BR2_PACKAGE_QT5BASE_SQLITE_NONE),-no-sql-sqlite)
endif

# 5.7 has no -qt-harfbuzz; the bundled copy is the default (-harfbuzz)
ifeq ($(BR2_PACKAGE_QT5BASE_HARFBUZZ),y)
ifeq ($(BR2_TOOLCHAIN_HAS_SYNC_4),y)
QT5_7_CONFIGURE_OPTS += -system-harfbuzz
QT5_7_DEPENDENCIES += harfbuzz
else
QT5_7_CONFIGURE_OPTS += -harfbuzz
QT5_7_LICENSE += , MIT (harfbuzz)
QT5_7_LICENSE_FILES += qtbase/src/3rdparty/harfbuzz-ng/COPYING
endif
else
QT5_7_CONFIGURE_OPTS += -no-harfbuzz
endif

ifeq ($(BR2_PACKAGE_QT5BASE_SYSLOG),y)
QT5_7_CONFIGURE_OPTS += -syslog
else
QT5_7_CONFIGURE_OPTS += -no-syslog
endif

QT5_7_CONFIGURE_OPTS += $(if $(BR2_PACKAGE_QT5BASE_EXAMPLES),-make,-nomake) examples

ifeq ($(BR2_PACKAGE_LIBINPUT),y)
QT5_7_CONFIGURE_OPTS += -libinput
QT5_7_DEPENDENCIES += libinput
else
QT5_7_CONFIGURE_OPTS += -no-libinput
endif

# only enable gtk support if libgtk3 X11 backend is enabled
ifeq ($(BR2_PACKAGE_LIBGTK3)$(BR2_PACKAGE_LIBGTK3_X11),yy)
QT5_7_CONFIGURE_OPTS += -gtk
QT5_7_DEPENDENCIES += libgtk3
else
QT5_7_CONFIGURE_OPTS += -no-gtk
endif

ifeq ($(BR2_PACKAGE_SYSTEMD),y)
QT5_7_CONFIGURE_OPTS += -journald
QT5_7_DEPENDENCIES += systemd
else
QT5_7_CONFIGURE_OPTS += -no-journald
endif

ifneq ($(QT5_7_CONFIG_FILE),)
define QT5_7_CONFIGURE_CONFIG_FILE
	cp $(QT5_7_CONFIG_FILE) $(@D)/qtbase/src/corelib/global/qconfig-buildroot.h
endef
endif

QT5_7_ARCH_CONFIG_FILE = $(@D)/qtbase/mkspecs/devices/linux-buildroot-g++/arch.conf
ifeq ($(BR2_TOOLCHAIN_HAS_LIBATOMIC),y)
# Qt needs atomics, which on various architectures are in -latomic
define QT5_7_CONFIGURE_ARCH_CONFIG
	printf 'LIBS += -latomic\n' >$(QT5_7_ARCH_CONFIG_FILE)
endef
endif

# This allows to use ccache when available
define QT5_7_CONFIGURE_HOSTCC
	$(SED) 's,^QMAKE_CC\s*=.*,QMAKE_CC = $(HOSTCC),' $(@D)/qtbase/mkspecs/common/g++-base.conf
	$(SED) 's,^QMAKE_CXX\s*=.*,QMAKE_CXX = $(HOSTCXX),' $(@D)/qtbase/mkspecs/common/g++-base.conf
endef

# Must be last so can override all options set by Buildroot
QT5_7_CONFIGURE_OPTS += $(call qstrip,$(BR2_PACKAGE_QT5BASE_CUSTOM_CONF_OPTS))

define QT5_7_CONFIGURE_CMDS
	mkdir -p $(@D)/qtbase/mkspecs/devices/linux-buildroot-g++/
	sed -e 's/@EGLFS_DEVICE@//g' -e 's|@QT_BUILD_TREE@|$(@D)|g' \
		$(QT5_7_PKGDIR)/qmake.conf.in > \
		$(@D)/qtbase/mkspecs/devices/linux-buildroot-g++/qmake.conf
	$(INSTALL) -m 0644 -D $(QT5_7_PKGDIR)/qplatformdefs.h \
		$(@D)/qtbase/mkspecs/devices/linux-buildroot-g++/qplatformdefs.h
	$(QT5_7_CONFIGURE_CONFIG_FILE)
	touch $(QT5_7_ARCH_CONFIG_FILE)
	$(QT5_7_CONFIGURE_ARCH_CONFIG)
	$(QT5_7_CONFIGURE_HOSTCC)
	mkdir -p $(@D)/bin
	(cd $(@D); \
		$(TARGET_MAKE_ENV) \
		PKG_CONFIG="$(PKG_CONFIG_HOST_BINARY)" \
		MAKEFLAGS="-j$(PARALLEL_JOBS) $(MAKEFLAGS)" \
		./qtbase/configure \
		-prefix /usr \
		-hostprefix $(HOST_DIR) \
		-headerdir /usr/include/qt5 \
		-sysroot $(STAGING_DIR) \
		-plugindir /usr/lib/qt/plugins \
		-examplesdir /usr/lib/qt/examples \
		-no-rpath \
		-nomake tests \
		-device linux-buildroot-g++ \
		-device-option CROSS_COMPILE="$(TARGET_CROSS)" \
		-device-option BR_COMPILER_CFLAGS="$(QT5_7_CFLAGS)" \
		-device-option BR_COMPILER_CXXFLAGS="$(QT5_7_CXXFLAGS)" \
		$(QT5_7_CONFIGURE_OPTS) \
	)
	# qmake resolves Qt modules of in-tree sub-projects (e.g. the aicdrm
	# plugin) against the staging sysroot unless it knows the build tree.
	# The sysroot may hold a different Qt version, so record the paths.
	printf 'QT_BUILD_TREE = %s\nQT_SOURCE_TREE = %s/qtbase\n' \
		$(@D) $(@D) >> $(@D)/.qmake.cache
endef

define QT5_7_BUILD_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) -C $(@D)
endef

define QT5_7_INSTALL_STAGING_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) -C $(@D) install
endef

# Before installing, remove files installed by any other Qt package built
# for this output (if it was ever built), so switching versions never
# leaves both versions mixed in target/staging. Overlapping files
# (symlinks, headers) are restored by the install steps that follow.
# Removal is driven by the other package's recorded .files-list*.txt
# install manifests.
# The wildcard below matches every qt5*-* build directory except this
# package, so no reference to other packages is needed here: dropping
# them later requires no change in this file.
# NOTE: registered on PRE_INSTALL_STAGING only; it must run exactly once
# because the staging install restores staging+host files while the target
# install restores only the target files.
QT5_7_OTHER_BDS = $(filter-out $(QT5_7_DIR),$(wildcard $(BUILD_DIR)/qt5*-*))
define QT5_7_REMOVE_OTHER_QT
	@for bd in $(QT5_7_OTHER_BDS); do \
		if [ -f $$bd/.files-list.txt ]; then \
			echo "Removing files installed by other Qt package ($$bd)"; \
			for list in .files-list.txt .files-list-staging.txt \
			            .files-list-host.txt .files-list-images.txt; do \
				[ -f $$bd/$$list ] || continue; \
				while IFS= read -r line; do \
					rel="$${line#*,}"; \
					[ -n "$$rel" ] || continue; \
					rel="$${rel#./}"; \
					case "$$rel" in /*|../*|..) continue;; esac; \
					case "$$list" in \
						.files-list.txt) f=$(TARGET_DIR)/$$rel ;; \
						.files-list-staging.txt) f=$(STAGING_DIR)/$$rel ;; \
						.files-list-host.txt) f=$(HOST_DIR)/$$rel ;; \
						.files-list-images.txt) f=$(BINARIES_DIR)/$$rel ;; \
						*) continue ;; \
					esac; \
					if [ -e "$$f" ] || [ -L "$$f" ]; then rm -f "$$f"; fi; \
				done < $$bd/$$list; \
			done; \
			rm -f $$bd/.stamp_built $$bd/.stamp_target_installed; \
		fi; \
	done
endef
QT5_7_PRE_INSTALL_STAGING_HOOKS += QT5_7_REMOVE_OTHER_QT
# The wildcard above also matches qt5-plugins-* and test-qt5-plugins-*,
# which link against the Qt in staging: their installed files were just
# removed. Invalidate their stamps so the same "make" run rebuilds and
# reinstalls them right after this Qt install.

define QT5_7_INSTALL_TARGET_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) -C $(@D) INSTALL_ROOT=$(@D)/tmp-target-install install
	rsync -arv $(@D)/tmp-target-install$(STAGING_DIR)/ $(TARGET_DIR)/
endef

# The file "qt.conf" can be used to override the hard-coded paths that are
# compiled into the Qt library. We need it to make "qmake" relocatable and
# tweak the per-package install pathes
define QT5_7_INSTALL_QT_CONF
	rm -f $(HOST_DIR)/bin/qt.conf
	sed -e "s|@@HOST_DIR@@|$(HOST_DIR)|" -e "s|@@STAGING_DIR@@|$(STAGING_DIR)|" \
		$(QT5_7_PKGDIR)/qt.conf.in > $(HOST_DIR)/bin/qt.conf
endef

QT5_7_POST_INSTALL_STAGING_HOOKS += QT5_7_INSTALL_QT_CONF

ifeq ($(BR2_PER_PACKAGE_DIRECTORIES),y)
define QT5_7_QT_CONF_FIXUP
	$(QT5_7_INSTALL_QT_CONF)
endef
endif

# Variable for other Qt applications to use
QT5_7_QMAKE = $(HOST_DIR)/bin/qmake -spec devices/linux-buildroot-g++


$(eval $(generic-package))
