################################################################################
#
# opencv5
#
################################################################################

OPENCV5_VERSION = 5.0.0
OPENCV5_SITE = $(call github,opencv,opencv,$(OPENCV5_VERSION))
OPENCV5_LICENSE = Apache-2.0
OPENCV5_LICENSE_FILES = LICENSE
OPENCV5_SUPPORTS_OUT_SOURCE_BUILD = YES

# Static test build for RISC-V Vector 1.0 (RVV 1.0) verification:
# - BUILD_SHARED_LIBS=OFF + -static: self-contained test binaries
#   (BR2_PACKAGE_OPENCV5_SDK_LIBS builds shared libraries instead)
# - WITH_HAL_RVV + CPU_BASELINE=RVV + RISCV_RVV_SCALABLE: enable the
#   hal/riscv-rvv implementation (RVV 1.0 intrinsics based)
# The buildroot toolchain (riscv64 gcv profile) does not enable the V
# extension by default, add -march=rv64gcv so that the RVV 1.0 intrinsics
# based hal/riscv-rvv code (and the CPU_BASELINE=RVV compiler check)
# can be compiled.
#
# Unlike 4.13.0, OpenCV 5.0.0 has full RISC-V FP16 (Zvfh/Zvfhmin) support:
# CPU_FP16 and RVV_ZVFH are known baseline optimizations, and the
# hal_intrin128.float16x8_FP16 test is really executed instead of being
# skipped when they are enabled.
ifeq ($(BR2_PACKAGE_OPENCV5_RVV_FP16),y)
OPENCV5_RVV_MARCH = rv64gcv_zvfh
OPENCV5_CPU_BASELINE = RVV;RVV_ZVFH
else
OPENCV5_RVV_MARCH = rv64gcv
OPENCV5_CPU_BASELINE = RVV
endif

OPENCV5_CFLAGS = $(TARGET_CFLAGS) -march=$(OPENCV5_RVV_MARCH)
OPENCV5_CXXFLAGS = $(TARGET_CXXFLAGS) -march=$(OPENCV5_RVV_MARCH)

OPENCV5_CONF_OPTS = \
	-DCMAKE_C_FLAGS="$(OPENCV5_CFLAGS)" \
	-DCMAKE_CXX_FLAGS="$(OPENCV5_CXXFLAGS)" \
	-DCMAKE_BUILD_TYPE=Release \
	-DBUILD_SHARED_LIBS=$(if $(BR2_PACKAGE_OPENCV5_SDK_LIBS),ON,OFF) \
	$(if $(BR2_PACKAGE_OPENCV5_SDK_LIBS),,-DCMAKE_EXE_LINKER_FLAGS="-static") \
	-DCMAKE_SKIP_INSTALL_RPATH=ON \
	-DWITH_HAL_RVV=ON \
	-DCPU_BASELINE="$(OPENCV5_CPU_BASELINE)" \
	-DRISCV_RVV_SCALABLE=ON \
	-DBUILD_ZLIB=ON \
	-DBUILD_PNG=ON \
	-DBUILD_TESTS=$(if $(BR2_PACKAGE_OPENCV5_BUILD_TESTS),ON,OFF) \
	-DINSTALL_TESTS=$(if $(BR2_PACKAGE_OPENCV5_BUILD_TESTS),ON,OFF) \
	-DWITH_OPENCL=OFF \
	-DWITH_OPENMP=OFF \
	-DWITH_PTHREADS_PF=OFF \
	-DWITH_IPP=OFF \
	-DWITH_ITT=OFF \
	-DWITH_TBB=OFF \
	-DWITH_EIGEN=OFF \
	-DWITH_LAPACK=OFF \
	-DWITH_FFMPEG=OFF \
	-DWITH_GTK=OFF \
	-DWITH_QT=OFF \
	-DWITH_V4L=OFF \
	-DWITH_VA=OFF \
	-DWITH_VA_INTEL=OFF \
	-DWITH_1394=OFF \
	-DWITH_GSTREAMER=OFF \
	-DWITH_WEBP=OFF \
	-DWITH_OPENEXR=OFF \
	-DWITH_TIFF=OFF \
	-DWITH_JASPER=OFF \
	-DWITH_PROTOBUF=OFF \
	-DOPENCV_GENERATE_PKGCONFIG=OFF \
	-DBUILD_DOCS=OFF \
	-DBUILD_EXAMPLES=OFF \
	-DBUILD_PERF_TESTS=OFF \
	-DBUILD_PACKAGE=OFF \
	-DBUILD_opencv_apps=OFF \
	-DBUILD_opencv_java=OFF \
	-DBUILD_opencv_python2=OFF \
	-DBUILD_opencv_python3=OFF \
	-DBUILD_opencv_world=OFF \
	-DBUILD_opencv_highgui=ON \
	-DBUILD_opencv_videoio=ON \
	-DBUILD_opencv_objdetect=ON \
	-DBUILD_opencv_calib=ON \
	-DBUILD_opencv_features=ON \
	-DBUILD_opencv_dnn=OFF \
	-DBUILD_opencv_photo=OFF \
	-DBUILD_opencv_video=OFF \
	-DBUILD_opencv_stitching=OFF \
	-DBUILD_opencv_ptcloud=OFF

# This is a static test build, only the opencv_test_* binaries are
# useful on the target, remove the static libraries and headers to
# save the (very limited) rootfs space.
define OPENCV5_CLEAN_INSTALL
	rm -rf $(TARGET_DIR)/usr/include/opencv5 \
	       $(TARGET_DIR)/usr/lib/libopencv_* \
	       $(TARGET_DIR)/usr/lib/cmake/opencv5 \
	       $(TARGET_DIR)/usr/lib/pkgconfig/opencv5.pc \
	       $(TARGET_DIR)/usr/share/opencv5 \
	       $(TARGET_DIR)/usr/bin/setup_vars_opencv5.sh
endef

# Shared libraries for other packages: install them to staging and keep
# them on the target.
ifeq ($(BR2_PACKAGE_OPENCV5_SDK_LIBS),y)
OPENCV5_INSTALL_STAGING = YES
else
OPENCV5_POST_INSTALL_TARGET_HOOKS += OPENCV5_CLEAN_INSTALL
endif

$(eval $(cmake-package))
