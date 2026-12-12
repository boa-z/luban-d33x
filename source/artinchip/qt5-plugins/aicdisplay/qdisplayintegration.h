/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef QDISPLAYINTEGRATION_H
#define QDISPLAYINTEGRATION_H

#include <qpa/qplatformintegration.h>
#include <qpa/qplatformnativeinterface.h>

#include "display/displaybackend.h"

class QDisplayScreen;
class QPlatformFontDatabase;
class QDisplayInputManager;
class QPlatformInputContext;
class QPlatformServices;

class QDisplayIntegration : public QPlatformIntegration, public QPlatformNativeInterface
{
public:
    explicit QDisplayIntegration(const QStringList &paramList);
    ~QDisplayIntegration();

    // Input handlers are created here: the event dispatcher exists at
    // this point, which QSocketNotifier/QTimer require.
    void initialize() override;

    bool hasCapability(Capability cap) const override;

    QPlatformWindow *createPlatformWindow(QWindow *window) const override;
    QPlatformBackingStore *createPlatformBackingStore(QWindow *window) const override;
    QPlatformPixmap *createPlatformPixmap(QPlatformPixmap::PixelType type) const override;
    QAbstractEventDispatcher *createEventDispatcher() const override;

    QPlatformFontDatabase *fontDatabase() const override;
    QPlatformInputContext *inputContext() const override { return m_inputContext; }
    QPlatformServices *services() const override;
    QPlatformNativeInterface *nativeInterface() const override;

    QList<QPlatformScreen *> screens() const { return m_screens; }

    // Rotates every screen by 0/90/180/270 degrees (clockwise) and
    // broadcasts the change through the standard Qt orientation and
    // geometry change notifications. The runtime trigger is a platform
    // control plane (see the rotation monitor in the .cpp): Qt leaves
    // the direction decision to the platform, applications only observe
    // QScreen::orientation()/orientationChanged().
    void setScreenRotation(int degrees);
    int rotationDegrees() const { return m_rotationDegrees; }

private:
    bool initDisplay();
    void logStartupBanner() const;
    void createInputHandlers();
    class RotationMonitor;
    void startRotationMonitor();

    DisplayBackend *m_backend;
    int m_rotationDegrees;
    QList<QPlatformScreen *> m_screens;
    QDisplayScreen *m_primaryScreen;
    QPlatformFontDatabase *m_fontDb;
    QPlatformInputContext *m_inputContext;
    RotationMonitor *m_rotationMonitor;
    QDisplayInputManager *m_inputManager = nullptr;

};

#endif // QDISPLAYINTEGRATION_H
