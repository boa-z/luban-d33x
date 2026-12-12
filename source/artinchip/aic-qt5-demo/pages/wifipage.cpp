/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "wifipage.h"

#include <QCoreApplication>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QPushButton>
#include <QResizeEvent>
#include <QSocketNotifier>
#include <QStringList>
#include <QTimer>
#include <QVBoxLayout>

#include <cstdio>
#include <cstring>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "services/wifiservice.h"
#include "theme/thememanager.h"
#include "theme/tokens.h"
#include "widgets/glasspanel.h"
#include "widgets/pathicon.h"
#include "widgets/videooverlay.h"
#include "widgets/videoprogressbar.h"

namespace {

/* Plain-HTTP sample: the media player has no TLS support and most public
 * CDNs now force HTTPS, so this is one of the few direct links left.
 * Override with AIC_QT5_DEMO_STREAM to point at a local server. */
constexpr const char *kNetworkTestStream =
    "http://vjs.zencdn.net/v/oceans.mp4";

constexpr const char *kStreamControlPath = "/tmp/aic_stream_ctrl";

QString streamUrl()
{
    QString url = QString::fromLocal8Bit(qgetenv("AIC_QT5_DEMO_STREAM"));
    if (url.isEmpty())
        url = QString::fromLatin1(kNetworkTestStream);

    return url;
}

QString playerPath()
{
    return QCoreApplication::applicationDirPath() +
           QStringLiteral("/aic_stream_player");
}

QLabel *makeFieldLabel(const QString &text, QWidget *parent)
{
    QLabel *label = new QLabel(text, parent);
    QFont font = label->font();
    font.setPixelSize(14);
    label->setFont(font);
    return label;
}

/* The two buttons a saved-network row can carry.  Both are outlined pills,
 * the row's action in the accent colour and the destructive one in the
 * danger colour, so the pair reads as a switch and a removal rather than
 * two equal-weight boxes.  They carry their own sheet rather than a rule in
 * the theme's, which keeps the two colours next to the only widgets that
 * use them; the rows are rebuilt on a theme change to pick up new ones. */
QString rowButtonStyle(const Aic::Palette &p, bool outlined)
{
    QColor tint = outlined ? p.accent : p.danger;
    tint.setAlpha(outlined ? 0x30 : 0x28);

    if (!outlined) {
        return QStringLiteral(
                   "QPushButton {"
                   "  background: #00000000; color: %1; border: 1px solid %1;"
                   "  border-radius: 10px; padding: 7px 14px; font-size: 14px;"
                   "}"
                   "QPushButton:hover { background: %2; }"
                   "QPushButton:pressed { background: %1; color: %3; }")
            .arg(p.danger.name(), tint.name(QColor::HexArgb), p.ink.name());
    }

    return QStringLiteral(
               "QPushButton {"
               "  background: #00000000; color: %1; border: 1px solid %1;"
               "  border-radius: 10px; padding: 7px 18px; font-size: 14px;"
               "}"
               "QPushButton:hover { background: %2; }"
               "QPushButton:pressed { background: %1; color: %3; }")
        .arg(p.accent.name(), tint.name(QColor::HexArgb), p.ink.name());
}

} // namespace

SignalBars::SignalBars(QWidget *parent)
    : QWidget(parent)
{
    setFixedSize(44, 30);
}

void SignalBars::setRssi(int rssi)
{
    if (m_rssi == rssi)
        return;

    m_rssi = rssi;
    update();
}

void SignalBars::paintEvent(QPaintEvent *)
{
    const Aic::Palette &p = ThemeManager::instance().palette();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(Qt::NoPen);

    int level = 0;
    if (m_rssi > -55)
        level = 4;
    else if (m_rssi > -65)
        level = 3;
    else if (m_rssi > -75)
        level = 2;
    else if (m_rssi > -85)
        level = 1;

    const qreal barW = 7.0;
    const qreal gap = 4.0;
    for (int i = 0; i < 4; i++) {
        const qreal h = 8.0 + i * 6.0;
        const QRectF bar(i * (barW + gap), height() - h, barW, h);
        painter.setBrush(i < level ? p.accent : p.border);
        painter.drawRoundedRect(bar, 2, 2);
    }
}

WifiPage::WifiPage(QWidget *parent)
    : PageBase(parent)
{
    setMouseTracking(true);

    m_setupPage = new QWidget(this);
    m_setupPage->setAttribute(Qt::WA_NoSystemBackground, true);
    m_setupPage->setAutoFillBackground(false);

    QVBoxLayout *root = new QVBoxLayout(m_setupPage);
    /* Top margin leaves room for the floating back button. */
    root->setContentsMargins(Aic::Metrics::PageMargin, 56,
                             Aic::Metrics::PageMargin, Aic::Metrics::PageMargin);
    root->setSpacing(Aic::Metrics::Gap);

    /* Status strip: state icon, layered text and a signal indicator. */
    const Aic::Palette &palette = ThemeManager::instance().palette();

    GlassPanel *status = new GlassPanel(QStringLiteral("网络状态"), m_setupPage);
    QHBoxLayout *statusRow = new QHBoxLayout;
    statusRow->setSpacing(20);

    m_stateIcon = new QLabel(status);
    m_stateIcon->setPixmap(PathIcon::pixmap(PathIcon::Wifi, 44, palette.accent));
    statusRow->addWidget(m_stateIcon, 0, Qt::AlignVCenter);

    QVBoxLayout *detailBox = new QVBoxLayout;
    detailBox->setSpacing(3);

    m_stateLabel = new QLabel(QStringLiteral("未连接"), status);
    QFont stateFont = m_stateLabel->font();
    stateFont.setPixelSize(28);
    stateFont.setWeight(QFont::DemiBold);
    m_stateLabel->setFont(stateFont);
    detailBox->addWidget(m_stateLabel);

    m_ssidLabel = new QLabel(QStringLiteral("--"), status);
    QFont ssidFont = m_ssidLabel->font();
    ssidFont.setPixelSize(18);
    ssidFont.setWeight(QFont::Medium);
    m_ssidLabel->setFont(ssidFont);
    detailBox->addWidget(m_ssidLabel);

    m_ipLabel = new QLabel(QStringLiteral("--"), status);
    QFont ipFont = m_ipLabel->font();
    ipFont.setPixelSize(13);
    m_ipLabel->setFont(ipFont);
    m_ipLabel->setStyleSheet(
        QStringLiteral("color: %1;").arg(palette.text2.name()));
    detailBox->addWidget(m_ipLabel);

    statusRow->addLayout(detailBox);
    statusRow->addStretch();

    m_signalBars = new SignalBars(status);
    statusRow->addWidget(m_signalBars, 0, Qt::AlignVCenter);

    m_signalLabel = new QLabel(QStringLiteral("--"), status);
    QFont signalFont = m_signalLabel->font();
    signalFont.setPixelSize(13);
    m_signalLabel->setFont(signalFont);
    m_signalLabel->setStyleSheet(
        QStringLiteral("color: %1;").arg(palette.text2.name()));
    statusRow->addWidget(m_signalLabel, 0, Qt::AlignVCenter);

    status->contentLayout()->addLayout(statusRow);
    root->addWidget(status);

    QHBoxLayout *row = new QHBoxLayout;
    row->setSpacing(Aic::Metrics::Gap);

    GlassPanel *portal = new GlassPanel(QStringLiteral("WiFi 配网"), m_setupPage);
    QVBoxLayout *pv = portal->contentLayout();

    QLabel *desc = makeFieldLabel(
        QStringLiteral("配网时设备会开启热点，\n用手机连接后即可选择网络。"),
        portal);
    desc->setWordWrap(true);
    pv->addWidget(desc);

    m_hintLabel = new QLabel(portal);
    m_hintLabel->setWordWrap(true);
    QFont hintFont = m_hintLabel->font();
    hintFont.setPixelSize(13);
    m_hintLabel->setFont(hintFont);
    pv->addWidget(m_hintLabel);
    pv->addStretch();

    m_setupButton = new QPushButton(QStringLiteral("配网"), portal);
    m_setupButton->setObjectName(QStringLiteral("accentButton"));
    m_setupButton->setMinimumHeight(Aic::Metrics::TouchTarget);
    pv->addWidget(m_setupButton);

    GlassPanel *saved = new GlassPanel(QStringLiteral("已保存网络"), m_setupPage);
    QVBoxLayout *sv = saved->contentLayout();

    m_emptyLabel = makeFieldLabel(QStringLiteral("暂无已保存的网络"), saved);
    sv->addWidget(m_emptyLabel);
    m_networkLayout = new QVBoxLayout;
    m_networkLayout->setSpacing(6);
    sv->addLayout(m_networkLayout);
    sv->addStretch();

    row->addWidget(portal, 1);
    row->addWidget(saved, 1);
    root->addLayout(row, 1);

    /* Stream page: a child process owns the decoder and the video layer,
     * so the UI can stop playback by simply killing it. */
    m_streamStatus = makeFieldLabel(QStringLiteral("正在准备…"), this);
    /* Nothing lays this label out, so it keeps the 100 px default width
     * and clips the longer status strings ("请先配置网络"). */
    m_streamStatus->setMinimumWidth(240);

    m_streamControls = new ControlBar(this);
    /* The controls float straight over the video here. */
    m_streamControls->setPlateVisible(false);
    QHBoxLayout *streamRow = new QHBoxLayout(m_streamControls);
    streamRow->setContentsMargins(16, 8, 16, 8);
    streamRow->setSpacing(14);

    m_playPause = new PlayButton(44, m_streamControls);
    m_playPause->setEnabled(false);
    streamRow->addWidget(m_playPause);

    m_progress = new VideoProgressBar(m_streamControls);
    m_progress->setEnabled(false);
    m_progress->setSeekHandler([this](qreal ratio) {
        if (m_duration > 0)
            sendCommand(QStringLiteral("seek %1")
                            .arg(static_cast<qint64>(m_duration * ratio)));
    });
    streamRow->addWidget(m_progress, 1);

    m_timeLabel = new QLabel(QStringLiteral("00:00 / 00:00"), m_streamControls);
    m_timeLabel->setFixedWidth(110);
    QFont timeFont = m_timeLabel->font();
    timeFont.setPixelSize(13);
    m_timeLabel->setFont(timeFont);
    m_timeLabel->setStyleSheet(QStringLiteral("color: #F5F7FA;"));
    streamRow->addWidget(m_timeLabel);

    /* Volume keys float on the left edge like the video page. */
    m_volumeUp = new OverlayButton(QStringLiteral("+"), 48, this);
    m_volumeUp->setVisible(false);
    m_volumeDown = new OverlayButton(QStringLiteral("-"), 48, this);
    m_volumeDown->setVisible(false);

    m_volumePopupTimer.setSingleShot(true);
    m_volumePopupTimer.setInterval(1500);
    connect(&m_volumePopupTimer, &QTimer::timeout, this, [this]() {
        m_volumePopup = false;
        update();
    });

    connect(m_volumeUp, &QPushButton::clicked, this, [this]() {
        changeVolume(10);
    });
    connect(m_volumeDown, &QPushButton::clicked, this, [this]() {
        changeVolume(-10);
    });
    connect(m_playPause, &QPushButton::clicked, this, [this]() {
        const bool playing = !m_playPause->isPlaying();
        sendCommand(playing ? QStringLiteral("play")
                            : QStringLiteral("pause"));
        m_playPause->setPlaying(playing);
    });

    m_playerProcess = new QProcess(this);
    m_playerProcess->setProcessChannelMode(QProcess::ForwardedChannels);
    connect(m_playerProcess, &QProcess::started, this, [this]() {
        m_streamStatus->setText(QStringLiteral("播放中"));
    });
    connect(m_playerProcess, &QProcess::errorOccurred,
            this, [this](QProcess::ProcessError) {
                if (m_streamActive)
                    m_streamStatus->setText(QStringLiteral("播放失败"));
                m_streamActive = false;
                update();
            });
    connect(m_playerProcess,
            QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            this, [this](int exitCode, QProcess::ExitStatus exitStatus) {
                if (!m_streamActive)
                    return;

                m_streamActive = false;
                const bool failed = exitStatus == QProcess::CrashExit ||
                                    exitCode != 0;
                m_streamStatus->setText(failed ? QStringLiteral("播放失败")
                                               : QStringLiteral("播放结束"));
                update();
            });

    m_backButton = new OverlayButton(QString(), 40, this);
    m_backButton->setGlyph(PathIcon::Back);

    connect(m_backButton, &QPushButton::clicked, this, [this]() {
        enterMode(Mode::List);
    });

    connect(m_setupButton, &QPushButton::clicked, this, []() {
        WifiService &wifi = WifiService::instance();
        if (wifi.status().state == WifiService::ApMode)
            wifi.stopSetup();
        else
            wifi.beginSetup();
    });

    WifiService &wifi = WifiService::instance();
    connect(&wifi, &WifiService::statusChanged, this, &WifiPage::syncStatus);
    connect(&wifi, &WifiService::networksChanged, this, &WifiPage::syncNetworks);
    connect(&wifi, &WifiService::busyChanged, this, &WifiPage::syncStatus);
    /* The labels and the saved-network row buttons both take their colours
     * from the palette, so both are refreshed on a theme change. */
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, [this]() {
        syncStatus();
        syncNetworks();
    });

    /* AIC_QT5_DEMO_WIFI_MODE=setup|stream opens a sub-page directly,
     * which lets the UI be captured without touch interaction. */
    const QByteArray initialMode = qgetenv("AIC_QT5_DEMO_WIFI_MODE");
    if (initialMode == "setup")
        enterMode(Mode::Setup);
    else if (initialMode == "stream")
        enterMode(Mode::Stream);
    else
        enterMode(Mode::List);

    syncStatus();
    syncNetworks();
}

QString WifiPage::title() const
{
    return QStringLiteral("WiFi");
}

void WifiPage::onEnter()
{
    WifiService::instance().refreshNetworks();
    syncStatus();
}

void WifiPage::onLeave()
{
    enterMode(Mode::List);
}

void WifiPage::enterMode(Mode mode)
{
    if (m_mode == Mode::Stream && mode != Mode::Stream)
        stopStream();

    m_mode = mode;
    m_pressedCard = -1;
    m_autoStartPending = false;

    m_setupPage->setVisible(mode == Mode::Setup);
    m_streamControls->setVisible(mode == Mode::Stream);
    m_streamStatus->setVisible(mode == Mode::Stream);
    m_volumeUp->setVisible(mode == Mode::Stream);
    m_volumeDown->setVisible(mode == Mode::Stream);
    m_backButton->setVisible(mode != Mode::List);

    if (mode == Mode::Setup)
        syncStatus();

    if (mode == Mode::Stream) {
        /* Play straight away when the link is up; otherwise tell the
         * user what is missing instead of leaving a black screen. */
        if (WifiService::instance().status().state == WifiService::Connected) {
            startStream(streamUrl());
        } else {
            m_autoStartPending = true;
            m_streamStatus->setText(streamNotice());
        }
    }

    update();
}

QString WifiPage::streamNotice() const
{
    return WifiService::instance().status().state == WifiService::Connecting
        ? QStringLiteral("正在连接网络…")
        : QStringLiteral("请先配置网络");
}

QRectF WifiPage::cardRect(int index) const
{
    const qreal cardW = 340.0;
    const qreal cardH = 300.0;
    const qreal gap = 40.0;
    const qreal total = cardW * 2.0 + gap;
    const qreal x = (width() - total) / 2.0 + index * (cardW + gap);
    const qreal y = (height() - cardH) / 2.0 + 16;

    return QRectF(x, y, cardW, cardH);
}

int WifiPage::cardAt(const QPoint &pos) const
{
    for (int i = 0; i < 2; i++) {
        if (cardRect(i).contains(pos))
            return i;
    }

    return -1;
}

void WifiPage::paintList(QPainter &painter)
{
    const Aic::Palette &p = ThemeManager::instance().palette();

    struct CardDef {
        PathIcon::Icon icon;
        const char *title;
        const char *subtitle;
        QColor accent;
    };
    const CardDef cards[2] = {
        { PathIcon::Wifi, "WiFi 配网", "连接网络\n管理已保存网络", p.accent },
        { PathIcon::Player, "网络播放器", "播放网络视频流\n验证网络质量", p.accent2 },
    };

    for (int i = 0; i < 2; i++) {
        const QRectF card = cardRect(i);
        const bool pressed = (m_pressedCard == i);
        const QColor &accent = cards[i].accent;

        QPainterPath path;
        path.addRoundedRect(card, 26, 26);

        QColor top = p.cardTop;
        QColor bottom = p.cardBottom;
        top.setAlpha(pressed ? 250 : 235);
        bottom.setAlpha(pressed ? 250 : 235);
        QLinearGradient body(card.topLeft(), card.bottomLeft());
        body.setColorAt(0.0, top);
        body.setColorAt(1.0, bottom);
        painter.fillPath(path, body);

        painter.save();
        painter.setClipPath(path);

        QColor glow = accent;
        glow.setAlpha(52);
        QRadialGradient radial(card.topRight() + QPointF(-36, 24), 220);
        radial.setColorAt(0.0, glow);
        glow.setAlpha(0);
        radial.setColorAt(1.0, glow);
        painter.fillRect(card, radial);
        painter.restore();

        const QPixmap icon = PathIcon::pixmap(cards[i].icon, 56, accent);
        painter.drawPixmap(QPointF(card.center().x() - 28, card.top() + 66),
                           icon);

        QFont titleFont = font();
        titleFont.setPixelSize(22);
        titleFont.setWeight(QFont::DemiBold);
        painter.setFont(titleFont);
        painter.setPen(p.text1);
        painter.drawText(QRectF(card.left(), card.top() + 150,
                                card.width(), 30),
                         Qt::AlignCenter,
                         QString::fromUtf8(cards[i].title));

        QFont subFont = font();
        subFont.setPixelSize(13);
        painter.setFont(subFont);
        painter.setPen(p.text2);
        painter.drawText(QRectF(card.left() + 20, card.top() + 192,
                                card.width() - 40, 60),
                         Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
                         QString::fromUtf8(cards[i].subtitle));
    }
}

void WifiPage::paintEvent(QPaintEvent *event)
{
    PageBase::paintEvent(event);

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    if (m_mode == Mode::List) {
        paintList(painter);
        return;
    }

    if (m_mode == Mode::Stream && m_streamActive) {
        /* Punch the full-screen stream rectangle out of the UI layer so
         * the mpp_disp video layer below it becomes visible. */
        paint_layer_hole(painter, QRectF(streamRect()),
                       ThemeManager::instance().palette().border);
    }

    /* Nothing to play yet: put the reason where the video would be
     * instead of leaving the page empty. */
    if (m_mode == Mode::Stream && m_autoStartPending && !m_streamActive) {
        QFont noticeFont = font();
        noticeFont.setPixelSize(32);
        noticeFont.setWeight(QFont::DemiBold);
        painter.setFont(noticeFont);
        painter.setPen(ThemeManager::instance().palette().text1);
        painter.drawText(rect(), Qt::AlignCenter, streamNotice());
    }

    /* Big centred readout while the volume keys are pressed. */
    if (m_mode == Mode::Stream && m_volumePopup)
        draw_volume_osd(painter, rect(), m_volume);
}

void WifiPage::resizeEvent(QResizeEvent *event)
{
    PageBase::resizeEvent(event);

    m_setupPage->setGeometry(rect());
    m_backButton->move(16, 14);
    m_streamStatus->move(m_backButton->x() + m_backButton->width() + 16, 20);

    /* Same plate placement as the video page. */
    m_streamControls->setGeometry(12, height() - 68, width() - 24, 64);

    const int centerY = height() / 2;
    m_volumeUp->move(16, centerY - 54);
    m_volumeDown->move(16, centerY + 2);
}

void WifiPage::mousePressEvent(QMouseEvent *event)
{
    if (m_mode == Mode::List && event->button() == Qt::LeftButton) {
        const int hit = cardAt(event->pos());
        if (hit >= 0) {
            m_pressedCard = hit;
            update();
            return;
        }
    }

    PageBase::mousePressEvent(event);
}

void WifiPage::mouseReleaseEvent(QMouseEvent *event)
{
    if (m_mode == Mode::List && m_pressedCard >= 0) {
        const int hit = cardAt(event->pos());
        if (hit == m_pressedCard)
            enterMode(hit == 0 ? Mode::Setup : Mode::Stream);

        m_pressedCard = -1;
        update();
        return;
    }

    PageBase::mouseReleaseEvent(event);
}

QRect WifiPage::streamRect() const
{
    return alignedPageRect();
}

QRect WifiPage::globalStreamRect() const
{
    return globalAlignedRect();
}

void WifiPage::startStream(const QString &url)
{
    m_streamActive = true;
    m_autoStartPending = false;
    m_duration = 0;
    m_streamStatus->setText(QStringLiteral("正在加载…"));
    m_playPause->setPlaying(true);
    m_playPause->setEnabled(false);
    m_progress->setEnabled(false);
    m_progress->setProgress(0.0);
    m_timeLabel->setText(QStringLiteral("00:00 / 00:00"));
    update();

    const QRect rect = globalStreamRect();
    QStringList args;
    args << url
         << QString::number(rect.x())
         << QString::number(rect.y())
         << QString::number(rect.width())
         << QString::number(rect.height())
         << QString::fromLatin1(kStreamControlPath);

    m_playerProcess->start(playerPath(), args);

    /* The player creates its socket while starting up; retry briefly. */
    QTimer::singleShot(400, this, [this]() {
        if (m_streamActive)
            connectStreamControl();
    });
}

void WifiPage::connectStreamControl()
{
    struct sockaddr_un addr;
    int fd;

    if (m_ctrlFd >= 0)
        return;

    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0)
        return;

    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, kStreamControlPath, sizeof(addr.sun_path) - 1);

    if (::connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        ::close(fd);
        /* The player binds its socket after the dynamic loader finishes;
         * keep trying while it is still starting up. */
        if (m_streamActive)
            QTimer::singleShot(300, this, [this]() {
                if (m_streamActive)
                    connectStreamControl();
            });
        return;
    }

    m_ctrlFd = fd;
    m_ctrlNotifier = new QSocketNotifier(fd, QSocketNotifier::Read, this);
    connect(m_ctrlNotifier, &QSocketNotifier::activated,
            this, &WifiPage::onStreamStatus);

    sendCommand(QStringLiteral("volume %1").arg(m_volume));
    m_streamStatus->setText(QStringLiteral("播放中"));
    m_playPause->setEnabled(true);
    m_progress->setEnabled(true);
}

void WifiPage::closeStreamControl()
{
    if (m_ctrlNotifier) {
        m_ctrlNotifier->setEnabled(false);
        m_ctrlNotifier->deleteLater();
        m_ctrlNotifier = nullptr;
    }

    if (m_ctrlFd >= 0) {
        ::close(m_ctrlFd);
        m_ctrlFd = -1;
    }
}

void WifiPage::stopStream()
{
    const bool wasActive = m_streamActive;

    m_streamActive = false;
    m_autoStartPending = false;

    closeStreamControl();

    if (m_playerProcess->state() != QProcess::NotRunning) {
        /* Killing the process tears down the decoder and the audio path
         * immediately; waiting for a graceful close can take tens of
         * seconds on a stalled stream. */
        m_playerProcess->kill();
        m_playerProcess->waitForFinished(1000);
    }

    if (!wasActive)
        return;

    m_streamStatus->setText(QStringLiteral("点击播放以验证网络"));
    m_playPause->setEnabled(false);
    m_progress->setEnabled(false);
    update();
}

void WifiPage::changeVolume(int delta)
{
    m_volume = qBound(0, m_volume + delta, 100);
    sendCommand(QStringLiteral("volume %1").arg(m_volume));

    // Show the value for a moment, like a TV OSD.
    m_volumePopup = true;
    m_volumePopupTimer.start();
    update();
}

void WifiPage::sendCommand(const QString &command)
{
    QByteArray data;

    if (m_ctrlFd < 0)
        return;

    data = command.toUtf8() + '\n';
    if (::write(m_ctrlFd, data.constData(), (size_t)data.size()) < 0)
        closeStreamControl();
}

void WifiPage::onStreamStatus()
{
    char buf[256];
    const ssize_t n = read(m_ctrlFd, buf, sizeof(buf) - 1);

    if (n <= 0) {
        closeStreamControl();
        return;
    }
    buf[n] = '\0';

    for (const QByteArray &line : QByteArray(buf).split('\n')) {
        long long pos = 0;
        long long duration = 0;

        if (sscanf(line.constData(), "POS %lld %lld", &pos, &duration) != 2)
            continue;

        m_duration = static_cast<int>(duration);
        if (m_duration > 0)
            m_progress->setProgress(static_cast<qreal>(pos) / m_duration);
        m_timeLabel->setText(QStringLiteral("%1 / %2")
                                 .arg(format_play_time(pos),
                                      format_play_time(duration)));
    }
}

void WifiPage::syncStatus()
{
    WifiService &wifi = WifiService::instance();
    const WifiService::Status &status = wifi.status();
    const Aic::Palette &p = ThemeManager::instance().palette();

    QString stateText;
    QString hint;
    QColor stateColor = p.text1;

    switch (status.state) {
    case WifiService::Connected:
        stateText = QStringLiteral("已连接");
        stateColor = p.success;
        break;
    case WifiService::Connecting:
        stateText = QStringLiteral("连接中");
        stateColor = p.warning;
        break;
    case WifiService::ApMode:
        stateText = QStringLiteral("配网中");
        stateColor = p.accent;
        hint = QStringLiteral(
                   "请用手机完成配网：\n"
                   "1. 连接热点 %1（无密码）\n"
                   "2. 打开浏览器访问 http://%2\n"
                   "3. 选择 WiFi 并输入密码，等待提示成功")
                   .arg(WifiService::apSsid(), WifiService::apIp());
        break;
    default:
        stateText = QStringLiteral("未连接");
        break;
    }

    m_stateLabel->setText(stateText);
    m_stateLabel->setStyleSheet(
        QStringLiteral("color: %1;").arg(stateColor.name()));
    m_stateIcon->setPixmap(PathIcon::pixmap(PathIcon::Wifi, 44, stateColor));

    QString ssid = status.ssid;
    QString ip = status.ip;
    if (status.state == WifiService::ApMode) {
        ssid = WifiService::apSsid();
        ip = WifiService::apIp();
    }

    m_ssidLabel->setText(ssid.isEmpty() ? QStringLiteral("--") : ssid);
    m_ipLabel->setText(ip.isEmpty() ? QStringLiteral("--") : ip);

    const bool connected = status.state == WifiService::Connected;
    m_signalBars->setRssi(connected ? status.rssi : -127);

    if (status.state == WifiService::ApMode)
        m_signalLabel->setText(QStringLiteral("热点 · 已开启"));
    else if (connected && status.rssi > -100)
        m_signalLabel->setText(QStringLiteral("%1 dBm").arg(status.rssi));
    else
        m_signalLabel->setText(QStringLiteral("--"));

    m_hintLabel->setText(hint);
    m_hintLabel->setVisible(!hint.isEmpty());

    const bool busy = wifi.busy();
    const bool apMode = status.state == WifiService::ApMode;

    QString setupText;
    if (apMode)
        setupText = QStringLiteral("停止配网");
    else if (!wifi.savedNetworks().isEmpty())
        setupText = QStringLiteral("重新配网");
    else
        setupText = QStringLiteral("配网");

    m_setupButton->setText(setupText);
    m_setupButton->setEnabled(!busy);

    /* The stream page was opened before the link settled: start playing
     * once, as soon as the link comes up. */
    if (m_mode == Mode::Stream && m_autoStartPending &&
        status.state == WifiService::Connected) {
        startStream(streamUrl());
    }
}

void WifiPage::syncNetworks()
{
    clearNetworkRows();

    const QVector<WifiService::Network> &networks =
        WifiService::instance().savedNetworks();
    m_emptyLabel->setVisible(networks.isEmpty());
    if (networks.isEmpty())
        return;

    const Aic::Palette &p = ThemeManager::instance().palette();

    for (const WifiService::Network &network : networks) {
        QWidget *line = new QWidget(this);
        QHBoxLayout *layout = new QHBoxLayout(line);
        layout->setContentsMargins(0, 4, 0, 4);
        layout->setSpacing(10);

        QLabel *icon = new QLabel(line);
        icon->setPixmap(PathIcon::pixmap(PathIcon::Wifi, 20,
                                         network.current ? p.accent : p.text3));
        layout->addWidget(icon);

        QLabel *name = makeFieldLabel(network.ssid, line);
        name->setStyleSheet(QStringLiteral("font-size: 15px;"));
        layout->addWidget(name);

        if (network.current) {
            QLabel *tag = makeFieldLabel(QStringLiteral("● 当前"), line);
            tag->setStyleSheet(
                QStringLiteral("color: %1; font-size: 13px;")
                    .arg(p.success.name()));
            layout->addWidget(tag);
        }

        layout->addStretch();

        const QString ssid = network.ssid;
        if (!network.current) {
            QPushButton *connectButton =
                new QPushButton(QStringLiteral("应用"), line);
            connectButton->setStyleSheet(rowButtonStyle(p, true));
            /* Rows are rebuilt at runtime, so they miss the window's
             * one-off focus sweep and would show a focus ring. */
            connectButton->setFocusPolicy(Qt::NoFocus);
            connect(connectButton, &QPushButton::clicked, this, [ssid]() {
                WifiService::instance().connectSaved(ssid);
            });
            layout->addWidget(connectButton);
        }

        QPushButton *removeButton = new QPushButton(QStringLiteral("删除"), line);
        removeButton->setStyleSheet(rowButtonStyle(p, false));
        removeButton->setFocusPolicy(Qt::NoFocus);
        connect(removeButton, &QPushButton::clicked, this, [ssid]() {
            WifiService::instance().removeSaved(ssid);
        });
        layout->addWidget(removeButton);

        m_networkLayout->addWidget(line);
        m_networkRows.append(line);
    }
}

void WifiPage::clearNetworkRows()
{
    for (QWidget *line : m_networkRows) {
        m_networkLayout->removeWidget(line);
        line->deleteLater();
    }

    m_networkRows.clear();
}
