TARGET = qaicdisplay

QT += \
    core-private gui-private

# Qt 5.9 split the platformsupport module into per-subsystem private
# modules; Qt 5.7 provides the aggregated platformsupport-private.
greaterThan(QT_MINOR_VERSION, 8) {
    QT += \
        service_support-private \
        eventdispatcher_support-private \
        fontdatabase_support-private \
        input_support-private \
        devicediscovery_support-private
} else {
    QT += platformsupport-private
}

CONFIG += link_pkgconfig silent c++11

# In-tree builds (inside a qtbase shadow build): pin the Qt module link
# path to the build tree. pkg-config may add "-L<staging>/usr/lib" before
# QT_MODULE_LIB_BASE, and when the staging sysroot holds a different Qt
# version (e.g. building Qt 5.7.1 while 5.x.x is installed) the linker
# would pick the wrong libQt5Gui.so. Standalone package builds resolve
# the modules from the installed Qt normally.
isEmpty(SDK_BUILD): LIBS += -L$$QT.gui.libs

INCLUDEPATH += $$(STAGING_DIR)/usr/local/include
LIBS += -L$$(STAGING_DIR)/usr/local/lib -lmpp_base
LIBS += -lpthread    # FlipWaiter thread, shared by the display backends

SOURCES = \
    main.cpp \
    display/displaybackend.cpp \
    display/flipwaiter.cpp \
    qdisplayintegration.cpp \
    qdisplayscreen.cpp \
    qdisplaywindow.cpp \
    qdisplaybackingstore.cpp \
    qdisplayplatformpixmap.cpp \
    paint/hwpaintengine.cpp \
    paint/aicpaintdevice.cpp \
    input/qdisplayinputmanager.cpp \
    input/qdisplaytouchdecoder.cpp \
    input/qdisplaytouchhandler.cpp

HEADERS = \
    display/displaybackend.h \
    display/flipwaiter.h \
    qdisplayintegration.h \
    qdisplayscreen.h \
    qdisplaywindow.h \
    qdisplaybackingstore.h \
    qdisplayplatformpixmap.h \
    paint/hwpaintengine.h \
    paint/aicpaintdevice.h \
    input/qdisplayinputmanager.h \
    input/qdisplaytouchdecoder.h \
    input/qdisplaytouchhandler.h

# Paint engine: ArtVG and GE2D are mutually exclusive in hardware, so
# at most one engine is compiled in. The qt5-plugins package passes
# AIC_DISPLAY_ARTVG=1 / AIC_DISPLAY_GE2D=1 according to
# BR2_PACKAGE_QT5_PLUGINS_AICDISPLAY_ENGINE_*. SoCs with ArtVG build
# only the ArtVG engine and link libartvg; GE2D chips build the GE2D
# engine and link libmpp_ge. With neither switch set no hardware engine
# is built and the backing store runs its CPU raster path
# (hwpaintengine.cpp returns no engine). AicPaintDevice is the paint
# device shared by both engines and is always built.
contains(AIC_DISPLAY_ARTVG, 1) {
    DEFINES += AIC_DISPLAY_ARTVG
    SOURCES += paint/artvg/artvgpaintengine.cpp \
        paint/artvg/artvgengine.cpp
    HEADERS += paint/artvg/artvgpaintengine.h \
        paint/artvg/artvgengine.h
    LIBS += -lartvg
} else:contains(AIC_DISPLAY_GE2D, 1) {
    DEFINES += AIC_DISPLAY_GE2D
    SOURCES += paint/ge2d/ge2dpaintengine.cpp \
        paint/ge2d/ge2dengine.cpp
    HEADERS += paint/ge2d/ge2dpaintengine.h \
        paint/ge2d/ge2dengine.h
    LIBS += -lmpp_ge
}

# Display backend: AIC_DISPLAY_BACKEND=drm|mpp_disp|fb is passed from the
# package to qmake; exactly one backend is compiled in. Appended after
# the SOURCES/HEADERS lists above (a "=" assignment would drop these).
contains(AIC_DISPLAY_BACKEND, fb) {
    DEFINES += AIC_DISPLAY_BACKEND_FB
    SOURCES += display/fb/fbbackend.cpp
    HEADERS += display/fb/fbbackend.h
} else {
    # Both remaining backends probe the DRM device and link libdrm.
    PKGCONFIG += libdrm
    contains(AIC_DISPLAY_BACKEND, mpp_disp) {
        # mpp_disp: present through the mpp_disp library of aic-mpp
        # (libmpp_disp) instead of owning planes/CRTC; screen buffers
        # stay on this side.
        DEFINES += AIC_DISPLAY_BACKEND_MPP_DISP
        SOURCES += display/mpp_disp/mpp_disp_backend.cpp
        HEADERS += display/mpp_disp/mpp_disp_backend.h
        LIBS += -lmpp_disp
    } else {
        SOURCES += display/drm/drmbackend.cpp
        HEADERS += display/drm/drmbackend.h
    }
}

OTHER_FILES += aicdisplay.json

PLUGIN_TYPE = platforms
PLUGIN_CLASS_NAME = QDisplayIntegrationPlugin
!equals(TARGET, $$QT_DEFAULT_QPA_PLUGIN): PLUGIN_EXTENDS = -
load(qt_plugin)

# Standalone package build (SDK_BUILD=1, qmake'd by the qt5-plugins
# package): keep the artifact in the current build dir instead of the
# Qt install tree. The link output already lands in DESTDIR, so the
# qt_plugin rule's trailing "mv" becomes a no-op.
!isEmpty(SDK_BUILD): DESTDIR = .
!isEmpty(SDK_BUILD): QMAKE_MOVE = true
