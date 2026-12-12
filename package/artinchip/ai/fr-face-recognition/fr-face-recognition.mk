FR_FACE_RECOGNITION_VERSION =
FR_FACE_RECOGNITION_ENABLE_TARBALL = NO
FR_FACE_RECOGNITION_ENABLE_PATCH = NO
# pkg-generic.mk defaults to flat artinchip/<basename>; explicitly bind AI owner.
FR_FACE_RECOGNITION_SRCROOT = $(TOPDIR)/source/artinchip/ai/fr-face-recognition
FR_FACE_RECOGNITION_SRCDIR = $(FR_FACE_RECOGNITION_SRCROOT)

FR_FACE_RECOGNITION_LICENSE = Apache-2.0, MIT
FR_FACE_RECOGNITION_LICENSE_FILES = LICENSE \
	assets/licenses/YuNet-LICENSE.txt \
	assets/licenses/SFace-LICENSE.txt

FR_FACE_RECOGNITION_DEPENDENCIES += test-common v4l-utils libdrm aic-mpp
# NV16 resize/warp/colour preprocessing (common/preprocess) uses OpenCV.
FR_FACE_RECOGNITION_DEPENDENCIES += opencv5
FR_FACE_RECOGNITION_CONF_OPTS += -DAI_PREPROCESS_OPENCV=ON
FR_FACE_RECOGNITION_CONF_OPTS += -DCMAKE_INSTALL_PREFIX=/usr/local
# Camera/display framework, worker client and helpers come from ai/common.
FR_FACE_RECOGNITION_CONF_OPTS += -DAI_SOURCE_ROOT=$(TOPDIR)/source/artinchip/ai

# The worker executables are installed ready to run and must not be stripped.
ifeq ($(BR2_PACKAGE_FR_FACE_RECOGNITION),y)
BR2_STRIP_EXCLUDE_FILES += yunet_worker sface_worker
endif

$(eval $(cmake-package))
