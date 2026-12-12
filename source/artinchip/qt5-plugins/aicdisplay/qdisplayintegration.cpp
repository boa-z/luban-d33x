/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#include "qdisplayintegration.h"
#include "qdisplayscreen.h"
#include "qdisplaywindow.h"
#include "qdisplaybackingstore.h"
#include "qdisplayplatformpixmap.h"
#include "qdisplay_util.h"
#include "input/qdisplayinputmanager.h"

#include <QtGui/qpa/qwindowsysteminterface.h>
#if (QT_VERSION >= QT_VERSION_CHECK(5, 9, 0))
#include <QtFontDatabaseSupport/private/qgenericunixfontdatabase_p.h>
#include <QtEventDispatcherSupport/private/qgenericunixeventdispatcher_p.h>
#else
/* Qt 5.7: the platformsupport module is not split yet */
#include <QtPlatformSupport/private/qgenericunixfontdatabase_p.h>
#include <QtPlatformSupport/private/qgenericunixeventdispatcher_p.h>
#endif
#include <QtCore/private/qcore_unix_p.h>

#include <QDebug>
#include <QGuiApplication>
#include <QWindow>
#include <QTimer>
#include <QFile>

QT_BEGIN_NAMESPACE

/* Run-time rotation control plane.
 *
 * Qt leaves the screen direction decision to the platform: QScreen has
 * no rotation setter and applications only observe orientation(). Two
 * bring-up/production triggers are supported here, both feeding
 * QDisplayIntegration::setScreenRotation():
 *   - QT5_QDISPLAY_ROTATION_FILE=<path>: polled every 500 ms, the file
 *     holds the wanted angle (0/90/180/270). A product daemon or key
 *     handler writes it to rotate on demand.
 *   - QT5_QDISPLAY_ROTATE_CYCLE=<ms>: debug helper cycling
 *     0/90/180/270 at the given interval to exercise the notification
 *     chain without any external control plane.
 */
class QDisplayIntegration::RotationMonitor : public QObject
{
public:
    RotationMonitor(QDisplayIntegration *integration)
        : m_integration(integration)
    {
        const int cycleMs = qgetenv("QT5_QDISPLAY_ROTATE_CYCLE").toInt();
        const QByteArray file = qgetenv("QT5_QDISPLAY_ROTATION_FILE");
        if (cycleMs > 0) {
            connect(&m_timer, &QTimer::timeout, this,
                    &RotationMonitor::cycleTick);
            m_timer.start(cycleMs);
        } else if (!file.isEmpty()) {
            m_file = QString::fromLocal8Bit(file);
            connect(&m_timer, &QTimer::timeout, this,
                    &RotationMonitor::pollFile);
            m_timer.start(500);
        }
    }

private:
    void applyIfChanged(int degrees)
    {
        if (degrees != 0 && degrees != 90 && degrees != 180 && degrees != 270)
            return;
        if (degrees == m_integration->rotationDegrees())
            return;
        m_integration->setScreenRotation(degrees);
    }
    void pollFile()
    {
        QFile f(m_file);
        if (!f.open(QIODevice::ReadOnly))
            return;
        bool ok = false;
        const int degrees = f.readAll().trimmed().toInt(&ok);
        if (ok)
            applyIfChanged(degrees);
    }
    void cycleTick()
    {
        applyIfChanged(m_nextAngle);
        m_nextAngle = (m_nextAngle + 90) % 360;
    }

    QDisplayIntegration *m_integration;
    QTimer m_timer;
    QString m_file;
    int m_nextAngle = 0;
};

QDisplayIntegration::QDisplayIntegration(const QStringList &paramList)
    : m_backend(nullptr)
    , m_rotationDegrees(qdisplay_rotation_from_env())
    , m_primaryScreen(nullptr)
    , m_fontDb(nullptr)
    , m_inputContext(nullptr)
    , m_rotationMonitor(nullptr)
{
    Q_UNUSED(paramList)

    if (!initDisplay()) {
        qFatal("QDisplayIntegration: Failed to initialize display backend");
        return;
    }

    // Create screen for each output
    for (int i = 0; i < m_backend->screenCount(); ++i) {
        QDisplayScreen *screen = new QDisplayScreen(m_backend, i,
                                                     m_rotationDegrees);
        m_screens.append(screen);
        if (i == 0)
            m_primaryScreen = screen;
#if (QT_VERSION >= QT_VERSION_CHECK(5, 8, 0))
        QWindowSystemInterface::handleScreenAdded(screen, i == 0);
#else
        /* Qt 5.7: QWindowSystemInterface::handleScreenAdded() is 5.8+;
         * register via the protected QPlatformIntegration::screenAdded()
         * (adds the QScreen to QGuiApplication::screens()). */
        screenAdded(screen, i == 0);
#endif
    }

}

QDisplayIntegration::~QDisplayIntegration()
{
    if (m_primaryScreen)
        m_primaryScreen->setFramePresentedCallback(nullptr);

    delete m_inputManager;
    m_inputManager = nullptr;
    delete m_rotationMonitor;

    for (QPlatformScreen *screen : m_screens) {
#if (QT_VERSION >= QT_VERSION_CHECK(5, 8, 0))
        QWindowSystemInterface::handleScreenRemoved(screen);
        delete screen;
#else
        /* Qt 5.7: destroyScreen() removes and deletes both the QScreen and
         * the QPlatformScreen; manual delete would crash on a pure virtual
         * call from the QScreen destructor. */
        destroyScreen(screen);
#endif
    }
    m_screens.clear();
    delete m_fontDb;
    if (m_backend) {
        m_backend->cleanup();
        delete m_backend;
    }
}

void QDisplayIntegration::initialize()
{
    QPlatformIntegration::initialize();

    startRotationMonitor();
    createInputHandlers();
}

bool QDisplayIntegration::initDisplay()
{
    // The backend is a build-time choice (AIC_DISPLAY_BACKEND=drm|mpp_disp|fb,
    // see aicdisplay.pro); createDisplayBackend() returns the one
    // compiled into this plugin.
    m_backend = createDisplayBackend();
    if (!m_backend)
        return false;

    if (!m_backend->init()) {
        qWarning("QDisplayIntegration: display backend init failed");
        delete m_backend;
        m_backend = nullptr;
        return false;
    }

    logStartupBanner();

    return true;
}

// Startup banner: the compiled-in backend and paint engine, and the
// screen geometry they are driving. The engine name shows the CPU
// raster override when QT5_QDISPLAY_PAINT_ENGINE=0 is set.
void QDisplayIntegration::logStartupBanner() const
{
#ifdef AIC_DISPLAY_BACKEND_FB
    const char *backendName = "fb";
#elif defined(AIC_DISPLAY_BACKEND_MPP_DISP)
    const char *backendName = "mpp_disp";
#else
    const char *backendName = "drm";
#endif
#ifdef AIC_DISPLAY_ARTVG
    const char *engineName = "artvg";
#elif defined(AIC_DISPLAY_GE2D)
    const char *engineName = "ge2d";
#else
    const char *engineName = "none";
#endif
    const char *cpuSuffix = qdisplay_cpu_raster_mode() ? ", cpu raster" : "";

    qInfo("aicdisplay: backend=%s panel=%dx%d buffers=%d engine=%s rotation=%d%s",
          backendName, m_backend->screenSize(0).width(),
          m_backend->screenSize(0).height(), m_backend->bufferCount(0),
          engineName, m_rotationDegrees, cpuSuffix);
}

void QDisplayIntegration::startRotationMonitor()
{
    const QByteArray cycle = qgetenv("QT5_QDISPLAY_ROTATE_CYCLE");
    const QByteArray file = qgetenv("QT5_QDISPLAY_ROTATION_FILE");
    if (cycle.isEmpty() && file.isEmpty())
        return;
    m_rotationMonitor = new RotationMonitor(this);
}

void QDisplayIntegration::setScreenRotation(int degrees)
{
    if (degrees != 0 && degrees != 90 && degrees != 180 && degrees != 270) {
        qWarning("QDisplayIntegration: invalid rotation %d", degrees);
        return;
    }

    if (degrees == m_rotationDegrees)
        return;

    // Deliver touch/expose events that were queued while the old angle was still current;
    // they must not be interpreted against the new geometry and touch transform.
    QWindowSystemInterface::flushWindowSystemEvents();

    m_rotationDegrees = degrees;

    // Update the platform screens first, then broadcast through the
    // standard Qt notifications: orientation before geometry.
    for (QPlatformScreen *ps : m_screens) {
        QDisplayScreen *ds = static_cast<QDisplayScreen *>(ps);
        QScreen *screen = ps->screen();
        ds->setRotation(degrees);
        if (!screen)
            continue;
        const QRect geo = ds->geometry();
        QWindowSystemInterface::handleScreenOrientationChange(
            screen, ds->orientation());
        QWindowSystemInterface::handleScreenGeometryChange(screen, geo,
                                                           geo);
    }
    qInfo("aicdisplay: rotation -> %d", degrees);

    // Start the touch transition: delivery pauses until a frame of the
    // new generation is presented (or the input manager's timeout fires).
    if (m_inputManager)
        m_inputManager->setRotation(degrees);

    // Qt does not move existing top-level windows when the screen
    // geometry changes; resize the windows on the affected screens to
    // the new geometry and force a full expose. Product windows are
    // full-screen, so the new geometry is the natural target.
    const QList<QWindow *> windows = QGuiApplication::topLevelWindows();
    for (QWindow *w : windows) {
        QPlatformScreen *ps = w->screen() ? w->screen()->handle() : nullptr;
        if (!ps || !m_screens.contains(ps))
            continue;
        const QRect target = static_cast<QDisplayScreen *>(ps)->geometry();
        if (w->geometry() != target)
            w->setGeometry(target);
        QWindowSystemInterface::handleExposeEvent(w, QRegion(target));
    }
}

bool QDisplayIntegration::hasCapability(Capability cap) const
{
    switch (cap) {
    case ThreadedPixmaps:
        return true;
    case MultipleWindows:
        return true;
    case WindowManagement:
        return false;
    default:
        return QPlatformIntegration::hasCapability(cap);
    }
}

QPlatformWindow *QDisplayIntegration::createPlatformWindow(QWindow *window) const
{
    QDisplayWindow *w = new QDisplayWindow(window);
    w->requestActivateWindow();
    return w;
}

QPlatformBackingStore *QDisplayIntegration::createPlatformBackingStore(QWindow *window) const
{
    if (!m_primaryScreen) {
        qWarning("QDisplayIntegration: no primary screen, cannot create backing store");
        return nullptr;
    }
    return new QDisplayBackingStore(window, m_primaryScreen);
}

QPlatformPixmap *QDisplayIntegration::createPlatformPixmap(
    QPlatformPixmap::PixelType type) const
{
    return new QDisplayPlatformPixmap(type);
}

QAbstractEventDispatcher *QDisplayIntegration::createEventDispatcher() const
{
    return createUnixEventDispatcher();
}

QPlatformFontDatabase *QDisplayIntegration::fontDatabase() const
{
    if (!m_fontDb)
        const_cast<QDisplayIntegration *>(this)->m_fontDb = new QGenericUnixFontDatabase();
    return m_fontDb;
}

QPlatformServices *QDisplayIntegration::services() const
{
    return QPlatformIntegration::services();
}

QPlatformNativeInterface *QDisplayIntegration::nativeInterface() const
{
    return const_cast<QDisplayIntegration *>(this);
}

void QDisplayIntegration::createInputHandlers()
{
    // Input handling: the manager owns the evdev keyboard and touch
    // devices. It also removes the generic evdev plugins from
    // QT_QPA_GENERIC_PLUGINS so Qt does not create a second device.
    m_inputManager = new QDisplayInputManager(this);
    m_inputManager->initialize(m_rotationDegrees);

    if (m_primaryScreen) {
        m_primaryScreen->setFramePresentedCallback([this](int generation) {
            if (!m_inputManager->rotationPending())
                return;
            // Only a frame of the current generation may switch touch
            // coordinates; stale frames are dropped in flush().
            if (generation != m_primaryScreen->rotationGeneration())
                return;
            // Frame-exact commit: switch the touch transform only after
            // a frame of the current generation has reached the panel.
            m_primaryScreen->waitPresentComplete();
            m_inputManager->commitRotation();
        });
    }
}

QT_END_NAMESPACE
