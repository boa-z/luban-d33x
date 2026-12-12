/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AIC_WIFIPAGE_H
#define AIC_WIFIPAGE_H

#include <QTimer>
#include <QVector>
#include <QWidget>

#include "pagebase.h"

class QLabel;
class QPushButton;
class QProcess;
class QSocketNotifier;
class QVBoxLayout;
class ControlBar;
class OverlayButton;
class PlayButton;
class VideoProgressBar;

/* Four-bar signal indicator driven by the RSSI value. */
class SignalBars : public QWidget
{
public:
    explicit SignalBars(QWidget *parent = nullptr);

    void setRssi(int rssi);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    int m_rssi = -127;
};

class WifiPage : public PageBase
{
    Q_OBJECT

public:
    explicit WifiPage(QWidget *parent = nullptr);

    QString title() const override;
    void onEnter() override;
    void onLeave() override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    enum class Mode {
        List,
        Setup,
        Stream,
    };

    void enterMode(Mode mode);
    void paintList(QPainter &painter);
    /* Why the player has nothing to show yet, from the current link
     * state.  Shared by the status line and the centred notice. */
    QString streamNotice() const;
    QRectF cardRect(int index) const;
    int cardAt(const QPoint &pos) const;

    void syncStatus();
    void syncNetworks();
    void clearNetworkRows();

    void startStream(const QString &url);
    void stopStream();
    void changeVolume(int delta);
    void connectStreamControl();
    void closeStreamControl();
    void sendCommand(const QString &command);
    void onStreamStatus();
    QRect streamRect() const;
    QRect globalStreamRect() const;

    Mode m_mode = Mode::List;
    int m_pressedCard = -1;

    /* Setup sub-page. */
    QWidget *m_setupPage = nullptr;
    QLabel *m_stateIcon = nullptr;
    QLabel *m_stateLabel = nullptr;
    QLabel *m_ssidLabel = nullptr;
    QLabel *m_ipLabel = nullptr;
    QLabel *m_signalLabel = nullptr;
    SignalBars *m_signalBars = nullptr;
    QLabel *m_hintLabel = nullptr;
    QPushButton *m_setupButton = nullptr;
    QLabel *m_emptyLabel = nullptr;
    QVBoxLayout *m_networkLayout = nullptr;
    QVector<QWidget *> m_networkRows;

    /* Network-stream probe: a child process draws into the mpp_disp
     * layer below this page, so stopping it never blocks the UI. The
     * control socket carries play/pause/seek/volume to that process. */
    QProcess *m_playerProcess = nullptr;
    QSocketNotifier *m_ctrlNotifier = nullptr;
    int m_ctrlFd = -1;
    ControlBar *m_streamControls = nullptr;
    PlayButton *m_playPause = nullptr;
    VideoProgressBar *m_progress = nullptr;
    QLabel *m_timeLabel = nullptr;
    OverlayButton *m_volumeUp = nullptr;
    OverlayButton *m_volumeDown = nullptr;
    QLabel *m_streamStatus = nullptr;
    bool m_streamActive = false;
    bool m_autoStartPending = false;
    int m_volume = 70;
    int m_duration = 0;
    bool m_volumePopup = false;
    QTimer m_volumePopupTimer;

    OverlayButton *m_backButton = nullptr;
};

#endif // AIC_WIFIPAGE_H
