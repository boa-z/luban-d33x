/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AIC_WIFISERVICE_H
#define AIC_WIFISERVICE_H

#include <QObject>
#include <QString>
#include <QThread>
#include <QTimer>
#include <QVector>

#include <atomic>
#include <functional>

/**
 * Drives the wifi_http_config portal on wlan0/wlan1 and mirrors its
 * state for the UI. All blocking portal calls run on a worker thread;
 * the one-second poll only issues fast wpa_ctrl queries.
 */
class WifiService : public QObject
{
    Q_OBJECT

public:
    enum State {
        Disconnected = 0,
        Connecting,
        Connected,
        ApMode,
    };

    struct Status {
        State state = Disconnected;
        QString ssid;
        QString ip;
        int rssi = -100;

        bool operator==(const Status &other) const
        {
            return state == other.state && ssid == other.ssid &&
                   ip == other.ip && rssi == other.rssi;
        }

        bool operator!=(const Status &other) const
        {
            return !(*this == other);
        }
    };

    struct Network {
        QString ssid;
        bool current = false;

        bool operator==(const Network &other) const
        {
            return ssid == other.ssid && current == other.current;
        }
    };

    static WifiService &instance();

    /* Portal identities shown to the phone during setup. */
    static QString apSsid() { return QStringLiteral("artinchip"); }
    static QString apIp() { return QStringLiteral("192.168.1.1"); }

    const Status &status() const { return m_status; }
    const QVector<Network> &savedNetworks() const { return m_networks; }
    bool busy() const { return m_busy; }

    void start();
    void beginSetup();
    void stopSetup();
    void connectSaved(const QString &ssid);
    void removeSaved(const QString &ssid);
    Q_INVOKABLE void refreshNetworks();

signals:
    void statusChanged();
    void networksChanged();
    void busyChanged();

private:
    WifiService();
    ~WifiService();

    void runAsync(const std::function<void()> &task);
    Q_INVOKABLE void startBringUp();
    void poll();

    Status m_status;
    QVector<Network> m_networks;
    QTimer m_timer;
    QThread *m_worker = nullptr;
    std::atomic_bool m_started{false};
    std::atomic_bool m_busy{false};
    int m_pollCount = 0;
    int m_networkRetries = 0;
};

#endif // AIC_WIFISERVICE_H
