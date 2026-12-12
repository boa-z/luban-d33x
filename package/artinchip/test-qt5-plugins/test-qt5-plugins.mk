################################################################################
#
# test-qt5-plugins
#
# Test application for the AIC Qt5 plugins package (aicdisplay QPA platform
# plugin and aicimage hardware image format plugin).
#
################################################################################

TEST_QT5_PLUGINS_VERSION =
TEST_QT5_PLUGINS_ENABLE_TARBALL = NO
TEST_QT5_PLUGINS_ENABLE_PATCH = NO

TEST_QT5_PLUGINS_DEPENDENCIES = $(if $(BR2_PACKAGE_QT5_X),qt5.15,$(if $(BR2_PACKAGE_QT5_7),qt5.7))

# CMakeLists.txt uses find_package(Qt5 ...), needs QT5 cmake configs from staging
TEST_QT5_PLUGINS_CONF_OPTS += \
	-DCMAKE_CXX_STANDARD=17 \
	-DCMAKE_CXX_STANDARD_REQUIRED=ON \
	-DCMAKE_AUTOMOC=ON

# The CMake cache records absolute paths to the Qt libraries (e.g.
# libQt5Widgets.so.5.7.1); when the Qt version in the staging sysroot
# changes, the cache goes stale and the package-level stamps do not
# cover it. Before building, compare the cached linker line against the
# Qt version currently installed in staging -- NOT the .config selection:
# the version switch is manual (make qt5.x-reinstall first, then rebuild
# this package), and during a full "make" the staging legitimately holds
# the old version until the reinstall step runs; comparing against
# .config there would reconfigure in an endless loop. (Checking the
# linker line itself is more robust than a version marker: a marker
# written before configure may get updated even when configure failed,
# hiding the stale cache.)
define TEST_QT5_PLUGINS_PURGE_STALE_CACHE
	@if [ -f $(@D)/CMakeFiles/test_qt5_plugins.dir/link.txt ]; then \
		staging_ver=$$(grep '^QT_VERSION' $(HOST_DIR)/mkspecs/qconfig.pri 2>/dev/null | awk '{print $$3}'); \
		if [ -n "$$staging_ver" ] && ! grep -q "$$staging_ver" $(@D)/CMakeFiles/test_qt5_plugins.dir/link.txt; then \
			echo "Qt version changed (staging=$$staging_ver): reconfiguring from scratch"; \
			rm -rf $(@D); \
			rm -f $(TEST_QT5_PLUGINS_DIR)/.stamp_configured; \
			$(MAKE) test-qt5-plugins-reconfigure; \
		fi; \
	fi
endef
TEST_QT5_PLUGINS_PRE_BUILD_HOOKS += TEST_QT5_PLUGINS_PURGE_STALE_CACHE

$(eval $(cmake-package))
