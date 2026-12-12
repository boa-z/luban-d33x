/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef QDISPLAYINPUTMANAGER_H
#define QDISPLAYINPUTMANAGER_H

#include <QObject>
#include <QString>
#include <QTimer>

class QDisplayTouchHandler;
class QEvdevKeyboardManager;

// Owns input policy and device lifecycle. QDisplayIntegration only
// delegates to this class, so input changes do not leak into the core
// QPA glue.
class QDisplayInputManager : public QObject
{
    Q_OBJECT
public:
    explicit QDisplayInputManager(QObject *parent = nullptr);
    ~QDisplayInputManager() override;

    void initialize(int rotationDegrees);
    // Starts a touch transition. The actual transform switch happens in
    // commitRotation(), called once a frame of the new generation is presented.
    void setRotation(int degrees);
    void commitRotation();
    bool rotationPending() const { return m_pendingRotation >= 0; }

private slots:
    void onRotationTimeout();

private:
    void sanitizeEnvironment();
    QString resolveTouchDevice() const;

    QDisplayTouchHandler *m_touchHandler = nullptr;
    QEvdevKeyboardManager *m_keyboardManager = nullptr;

    bool m_enabled = true;
    bool m_externalTouch = false;
    bool m_invertX = false;
    bool m_invertY = false;
    int m_pendingRotation = -1;
    static const int kRotationTimeoutMs = 500;
    QTimer m_rotationTimer;
    QString m_touchDeviceOverride;
    QString m_touchOptions;
    QString m_keyboardSpec;
};

#endif // QDISPLAYINPUTMANAGER_H
