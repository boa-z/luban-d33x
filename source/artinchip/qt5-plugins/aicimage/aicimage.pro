TARGET = qaicimage

QT += gui

CONFIG += plugin silent

INCLUDEPATH += $$(STAGING_DIR)/usr/local/include
LIBS += -L$$(STAGING_DIR)/usr/local/lib -lmpp_decoder -lmpp_base
# AIC_MPP_GE=1 (passed by the qt5-plugins package when
# BR2_PACKAGE_AIC_MPP_GE is set): GE2D CSC in aicimagehandler.cpp is
# compiled in and libmpp_ge is linked.
!isEmpty(AIC_MPP_GE) {
    DEFINES += AIC_MPP_GE
    LIBS += -lmpp_ge
}

SOURCES = \
    main.cpp \
    aicimagehandler.cpp

HEADERS = \
    aicimagehandler.h

OTHER_FILES += aicimage.json

PLUGIN_TYPE = imageformats
PLUGIN_CLASS_NAME = AicImagePlugin
load(qt_plugin)

# Standalone package build (SDK_BUILD=1, qmake'd by the qt5-plugins
# package): keep the artifact in the current build dir instead of the
# Qt install tree. The link output already lands in DESTDIR, so the
# qt_plugin rule's trailing "mv" becomes a no-op.
!isEmpty(SDK_BUILD): DESTDIR = .
!isEmpty(SDK_BUILD): QMAKE_MOVE = true
