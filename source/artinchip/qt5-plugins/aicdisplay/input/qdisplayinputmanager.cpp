/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "qdisplayinputmanager.h"

#include "qdisplaytouchhandler.h"

#include <QDebug>
#include <QScopedPointer>
#include <QStringList>

#ifndef QT_NO_EVDEV
#if QT_VERSION >= QT_VERSION_CHECK(5, 9, 0)
#include <QtInputSupport/private/qevdevkeyboardmanager_p.h>
#include <QtDeviceDiscoverySupport/private/qdevicediscovery_p.h>
#else
#include <QtPlatformSupport/private/qevdevkeyboardmanager_p.h>
#include <QtPlatformSupport/private/qdevicediscovery_p.h>
#endif
#endif

QDisplayInputManager::QDisplayInputManager(QObject *parent)
    : QObject(parent)
    , m_touchHandler(nullptr)
    , m_keyboardManager(nullptr)
    , m_enabled(true)
    , m_externalTouch(false)
    , m_invertX(false)
    , m_invertY(false)
{
    m_rotationTimer.setSingleShot(true);
    m_rotationTimer.setInterval(kRotationTimeoutMs);
    connect(&m_rotationTimer, &QTimer::timeout,
            this, &QDisplayInputManager::onRotationTimeout);
}

QDisplayInputManager::~QDisplayInputManager()
{
    delete m_touchHandler;
    m_touchHandler = nullptr;

#ifndef QT_NO_EVDEV
    delete m_keyboardManager;
    m_keyboardManager = nullptr;
#endif
}

void QDisplayInputManager::initialize(int rotationDegrees)
{
#ifndef QT_NO_EVDEV
    sanitizeEnvironment();
    if (!m_enabled)
        return;

    // Created here, not in the integration constructor: QSocketNotifier
    // needs the event dispatcher, which exists after initialize().
    m_keyboardManager = new QEvdevKeyboardManager(
                QLatin1String("EvdevKeyboard"), m_keyboardSpec, this);

    if (m_externalTouch) {
        qWarning("aicdisplay: external touch plugin configured; "
                 "built-in touch handler disabled");
        return;
    }

    const QString node = resolveTouchDevice();
    if (node.isEmpty()) {
        qWarning("aicdisplay: no touch device found");
        return;
    }

    m_touchHandler = new QDisplayTouchHandler(
                node, rotationDegrees, m_invertX, m_invertY, this);

    if (!m_touchHandler->isValid()) {
        qWarning("aicdisplay: touch handler failed on %s", qPrintable(node));
        delete m_touchHandler;
        m_touchHandler = nullptr;
    }

#else
    Q_UNUSED(rotationDegrees)
#endif
}

void QDisplayInputManager::setRotation(int degrees)
{
    m_pendingRotation = degrees;
    if (m_touchHandler)
        m_touchHandler->beginRotationTransition(degrees);
    // If no frame of the new generation arrives (hidden window, repeated
    // drops, failed swap), do not leave touch delivery paused forever.
    m_rotationTimer.start();
}

void QDisplayInputManager::commitRotation()
{
    m_rotationTimer.stop();
    if (m_pendingRotation < 0)
        return;
    if (m_touchHandler)
        m_touchHandler->commitRotation(m_pendingRotation);
    m_pendingRotation = -1;
}

void QDisplayInputManager::sanitizeEnvironment()
{
    if (qgetenv("QT5_QDISPLAY_INPUT") == QByteArray("0")) {
        m_enabled = false;
        qInfo("aicdisplay: input takeover disabled by QT5_QDISPLAY_INPUT=0");
        return;
    }

    // Merge legacy touch parameters. Rotation is owned by the plugin, so
    // "rotate=" is intentionally dropped.
    const QByteArray legacyTouch =
            qgetenv("QT_QPA_EVDEV_TOUCHSCREEN_PARAMETERS");
    if (!legacyTouch.isEmpty()) {
        const QStringList args =
                QString::fromLocal8Bit(legacyTouch).split(QLatin1Char(':'));
        QStringList options;
        for (const QString &arg : args) {
            if (arg.isEmpty())
                continue;
            if (arg.startsWith(QLatin1String("/dev/"))) {
                if (m_touchDeviceOverride.isEmpty())
                    m_touchDeviceOverride = arg;
            } else if (arg.startsWith(QLatin1String("rotate="))) {
                // Rotation is supplied by setRotation().
            } else {
                options << arg;
            }
        }
        if (m_touchOptions.isEmpty())
            m_touchOptions = options.join(QLatin1Char(':'));
        qunsetenv("QT_QPA_EVDEV_TOUCHSCREEN_PARAMETERS");
    }

    const QByteArray touchDevice = qgetenv("QT5_QDISPLAY_TOUCH_DEVICE");
    if (!touchDevice.isEmpty())
        m_touchDeviceOverride = QString::fromLocal8Bit(touchDevice);

    const QByteArray touchOptions = qgetenv("QT5_QDISPLAY_TOUCH_OPTIONS");
    if (!touchOptions.isEmpty())
        m_touchOptions = QString::fromLocal8Bit(touchOptions);

    const QStringList optionArgs = m_touchOptions.split(QLatin1Char(':'));
    m_invertX = optionArgs.contains(QStringLiteral("invertx"));
    m_invertY = optionArgs.contains(QStringLiteral("inverty"));

    // Merge legacy keyboard parameters and unset the variable, otherwise
    // the Qt manager uses the env value instead of the spec built here.
    m_keyboardSpec = QString::fromLocal8Bit(
                qgetenv("QT_QPA_EVDEV_KEYBOARD_PARAMETERS"));

    const QByteArray keyboardDevice = qgetenv("QT5_QDISPLAY_KEYBOARD_DEVICE");
    const QByteArray keyboardOptions = qgetenv("QT5_QDISPLAY_KEYBOARD_OPTIONS");
    if (!keyboardDevice.isEmpty() || !keyboardOptions.isEmpty()) {
        QStringList parts;
        if (!keyboardDevice.isEmpty())
            parts << QString::fromLocal8Bit(keyboardDevice);
        if (!keyboardOptions.isEmpty())
            parts << QString::fromLocal8Bit(keyboardOptions);
        m_keyboardSpec = parts.join(QLatin1Char(':'));
    }
    qunsetenv("QT_QPA_EVDEV_KEYBOARD_PARAMETERS");

    // Remove evdev plugins we now own; keep unrelated plugins. If another
    // touch source (tslib/tuiotouch) is configured, do not create a
    // second touch device.
    const QByteArray generic = qgetenv("QT_QPA_GENERIC_PLUGINS");
    if (!generic.isEmpty()) {
        QStringList kept;
        bool removedTouch = false;
        bool removedKeyboard = false;

        const QStringList items = QString::fromLatin1(generic).split(QLatin1Char(','));
        for (const QString &raw : items) {
            const QString item = raw.trimmed();
            if (item.isEmpty())
                continue;

            const QString key = item.section(QLatin1Char(':'), 0, 0);
            if (key.compare(QStringLiteral("evdevtouch"),
                            Qt::CaseInsensitive) == 0) {
                removedTouch = true;
                continue;
            }
            if (key.compare(QStringLiteral("evdevkeyboard"),
                            Qt::CaseInsensitive) == 0) {
                removedKeyboard = true;
                continue;
            }
            if (key.compare(QStringLiteral("tslib"),
                            Qt::CaseInsensitive) == 0 ||
                key.compare(QStringLiteral("tuiotouch"),
                            Qt::CaseInsensitive) == 0) {
                m_externalTouch = true;
            }
            kept << item;
        }

        if (kept.isEmpty())
            qunsetenv("QT_QPA_GENERIC_PLUGINS");
        else
            qputenv("QT_QPA_GENERIC_PLUGINS",
                    kept.join(QLatin1Char(',')).toLocal8Bit());

        qInfo("aicdisplay: generic input filter: removed touch=%d "
              "keyboard=%d externalTouch=%d",
              int(removedTouch), int(removedKeyboard), int(m_externalTouch));
    }

    qInfo("aicdisplay: input takeover enabled (touch=%s keyboard=%s)",
          m_touchDeviceOverride.isEmpty()
          ? "auto" : qPrintable(m_touchDeviceOverride),
          m_keyboardSpec.isEmpty()
          ? "auto" : qPrintable(m_keyboardSpec));
}

QString QDisplayInputManager::resolveTouchDevice() const
{
    if (!m_touchDeviceOverride.isEmpty())
        return m_touchDeviceOverride;

#ifndef QT_NO_EVDEV
    QScopedPointer<QDeviceDiscovery> discovery(
                QDeviceDiscovery::create(QDeviceDiscovery::Device_Touchscreen |
                                         QDeviceDiscovery::Device_Touchpad));
    if (discovery) {
        const QStringList devices = discovery->scanConnectedDevices();
        if (!devices.isEmpty())
            return devices.first();
    }
#endif
    return QString();
}

void QDisplayInputManager::onRotationTimeout()
{
    if (m_pendingRotation < 0)
        return;

    qWarning("aicdisplay: rotation commit timed out after %d ms, "
             "forcing touch transform %d",
             kRotationTimeoutMs, m_pendingRotation);

    // Keep touch usable: commit the latest pending angle even though the
    // plugin has not observed a matching frame. The warning above is the
    // signal that the frame pipeline is stuck.
    commitRotation();
}
