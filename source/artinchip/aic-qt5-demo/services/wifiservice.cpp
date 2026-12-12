/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "wifiservice.h"

#include <QDebug>

extern "C" {
#include "wifi_http_config.h"
}

namespace {

constexpr const char *kStaIfname = "wlan0";

/* How long to keep the portal bring-up out of the way of the first frames.
 * That bring-up forks and execs its way through ifconfig, wpa_supplicant
 * and the AP helpers; the demo is judged on how fast the UI appears, so it
 * must not compete with the first paints. */
constexpr int kPortalStartDelayMs = 300;

/* QThread::create() is Qt 5.10+ and this SDK also ships Qt 5.7.1, so the
 * worker body goes through a small subclass instead. */
class TaskThread : public QThread
{
public:
    explicit TaskThread(std::function<void()> task)
        : m_task(std::move(task)) {}

protected:
    void run() override { m_task(); }

private:
    std::function<void()> m_task;
};

} // namespace

WifiService &WifiService::instance()
{
    static WifiService service;
    return service;
}

WifiService::WifiService()
{
    // The portal only accepts fast wpa_ctrl queries here; slow bring-up
    // runs on the worker thread so the UI never freezes.
    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, &WifiService::poll);
    m_timer.start();
}

WifiService::~WifiService()
{
    /* runAsync() hands its task to a worker thread that outlives the call.
     * Dying while it still runs would let it touch this object after the
     * members are gone, so wait for it, exactly as the std::thread version
     * used to join. */
    if (m_worker) {
        m_worker->wait();
        delete m_worker;
        m_worker = nullptr;
    }
}

void WifiService::runAsync(const std::function<void()> &task)
{
    if (m_busy.exchange(true))
        return;

    /* The task before this one has cleared m_busy already, so its thread is
     * on the way out; wait() returns immediately and frees its handle. */
    if (m_worker) {
        m_worker->wait();
        delete m_worker;
    }

    m_worker = new TaskThread([this, task]() {
        task();
        m_busy = false;
        emit busyChanged();
    });
    m_worker->start();

    emit busyChanged();
}

void WifiService::start()
{
    if (m_started.exchange(true))
        return;

    /* Delayed so the bring-up stays clear of the first frames; from there
     * it runs on the worker, where the portal library does its own waiting
     * for wlan0. */
    QTimer::singleShot(kPortalStartDelayMs, this, &WifiService::startBringUp);
}

void WifiService::startBringUp()
{
    /* Manual mode: the setup AP only appears after the user asks for it
     * from the wireless page. */
    runAsync([this] {
        if (wifi_cfg_start_manual(kStaIfname, apIp().toUtf8().constData(),
                                  apSsid().toUtf8().constData()) < 0) {
            /* The library waits 10 s for wlan0 itself, so getting here
             * means that wait expired or wpa_supplicant would not start.
             * Retry straight from here: the frames are long on screen by
             * now, so the start-up delay no longer applies. */
            qWarning() << "wifi_cfg_start failed, retrying";
            /* Queued, not a timer: this call comes from the worker thread,
             * which has no event loop for a timer to live in. */
            QMetaObject::invokeMethod(this, "startBringUp",
                                      Qt::QueuedConnection);
        }
    });
}

void WifiService::beginSetup()
{
    runAsync([] {
        if (wifi_cfg_ap_start() < 0)
            qWarning() << "wifi_cfg_ap_start failed";
    });
}

void WifiService::stopSetup()
{
    /* Only the AP goes away; the station monitor keeps running so a
     * later beginSetup() can raise the portal again. */
    runAsync([] { wifi_cfg_ap_stop(); });
}

void WifiService::connectSaved(const QString &ssid)
{
    const QByteArray name = ssid.toUtf8();
    runAsync([name] {
        if (wifi_cfg_connect_saved(name.constData()) < 0)
            qWarning() << "wifi_cfg_connect_saved failed for" << name;
    });
}

void WifiService::removeSaved(const QString &ssid)
{
    const QByteArray name = ssid.toUtf8();
    runAsync([this, name] {
        if (wifi_cfg_remove_saved(name.constData()) < 0)
            qWarning() << "wifi_cfg_remove_saved failed for" << name;
        /* Picked up by the next poll; the extra refresh hides the latency.
         * Queued rather than timed: no event loop out here. */
        QMetaObject::invokeMethod(this, "refreshNetworks",
                                  Qt::QueuedConnection);
    });
}

void WifiService::refreshNetworks()
{
    struct wifi_cfg_network saved[8];

    const int count = wifi_cfg_list_saved(saved, 8);

    /* wpa_supplicant is busy while switching networks and can time out;
     * an error must not blank the list the user is looking at. Retry
     * soon after so the current-network marker catches up promptly. */
    if (count < 0) {
        if (m_networkRetries < 3) {
            m_networkRetries++;
            QTimer::singleShot(800, this, &WifiService::refreshNetworks);
        }
        return;
    }

    m_networkRetries = 0;

    QVector<Network> networks;
    for (int i = 0; i < count; i++) {
        Network network;
        network.ssid = QString::fromUtf8(saved[i].ssid);
        network.current = saved[i].current != 0;
        networks.append(network);
    }

    if (networks == m_networks)
        return;

    m_networks = networks;
    emit networksChanged();
}

void WifiService::poll()
{
    if (!m_started)
        return;

    struct wifi_cfg_status raw;
    if (wifi_cfg_get_status(&raw) == 0) {
        Status status;
        status.state = static_cast<State>(raw.state);
        status.ssid = QString::fromUtf8(raw.ssid);
        status.ip = QString::fromLatin1(raw.ip);
        status.rssi = raw.rssi;

        if (status != m_status) {
            m_status = status;
            emit statusChanged();
        }
    }

    // Saved networks change rarely; a five-second cadence is enough and
    // keeps the wpa_supplicant control socket free for the status poll.
    if (++m_pollCount % 5 == 0)
        refreshNetworks();
}
