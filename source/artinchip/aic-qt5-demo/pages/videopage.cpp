/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "videopage.h"

#include <QDebug>
#include <QFile>
#include <QFont>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPushButton>
#include <QResizeEvent>
#include <QTimer>
#include <QtMath>

#include <functional>

#include "services/videoservice.h"
#include "theme/thememanager.h"
#include "theme/tokens.h"
#include "widgets/pathicon.h"
#include "widgets/videooverlay.h"
#include "widgets/videoprogressbar.h"

namespace {

QString appDir()
{
    const QByteArray env = qgetenv("AIC_QT5_DEMO_DIR");
    if (!env.isEmpty())
        return QString::fromLocal8Bit(env);
    return QStringLiteral("/usr/local/aic-qt5-demo");
}

} // namespace

VideoPage::VideoPage(QWidget *parent)
    : PageBase(parent)
{
    m_video = new VideoService(this);

    m_controls = new ControlBar(this);

    QHBoxLayout *layout = new QHBoxLayout(m_controls);
    layout->setContentsMargins(16, 8, 16, 8);
    layout->setSpacing(14);

    m_playButton = new PlayButton(48, m_controls);

    m_timeLabel = new QLabel(QStringLiteral("00:00 / 00:00"), m_controls);
    m_timeLabel->setFixedWidth(110);
    QFont timeFont = m_timeLabel->font();
    timeFont.setPixelSize(13);
    m_timeLabel->setFont(timeFont);
    // Bright video frames wash out the default text colour; keep it light
    // on top of the control bar's dark plate.
    m_timeLabel->setStyleSheet(QStringLiteral("color: #F5F7FA;"));

    m_progressBar = new VideoProgressBar(m_controls);
    m_progressBar->setEnabled(false);
    m_progressBar->setSeekHandler([this](qreal ratio) {
        commitSeek(ratio);
    });
    // Video scrub (storyboard style): the main player keeps playing while
    // the local thumbnail for the target time is shown in the middle. The
    // release handler commits the final position.
    m_progressBar->setDragHandler([this](qreal ratio) {
        const qint64 duration = m_video->duration();
        if (!m_video->isOpen() || duration <= 0)
            return;

        m_previewTime = static_cast<qint64>(duration * ratio);
        m_timeLabel->setText(QStringLiteral("%1 / %2")
                                 .arg(format_play_time(m_previewTime),
                                      format_play_time(duration)));

        if (!m_previewActive)
            return;

        const int maxIndex = qMax(0,
            static_cast<int>((duration - 1) / kThumbIntervalMs));
        const int index = qBound(0,
            static_cast<int>(m_previewTime / kThumbIntervalMs), maxIndex);
        if (index == m_thumbIndex)
            return;

        // Pull from the preloaded cache: decoding a JPEG here would stall
        // the GUI thread exactly while the decoder is re-seeked.
        if (index >= m_thumbCache.size() || m_thumbCache[index].isNull())
            return;

        m_thumbIndex = index;
        m_previewThumb = m_thumbCache[index];
        update();
    });
    m_progressBar->setDragStateHandler([this](bool dragging) {
        m_scrubbing = dragging;

        const bool preview = dragging && m_mode == Mode::Video &&
            QFile::exists(appDir() +
                          QStringLiteral("/media/thumbs/thumb_00.jpg"));
        m_previewActive = preview;
        if (preview) {
            m_thumbIndex = -1;
            m_previewThumb = QImage();
        }
        update();
    });

    layout->addWidget(m_playButton);
    layout->addWidget(m_timeLabel);
    layout->addWidget(m_progressBar, 1);

    // Frameless overlay controls: the compositing probe switch lives in
    // the top-right corner of the picture, the volume keys stack on the
    // left edge. Both are page children, not part of the control strip.
    const QString overlayStyle = QStringLiteral(
        "QPushButton { background: rgba(28, 38, 58, 200); color: #F5F7FA;"
        " border: 1px solid rgba(255, 255, 255, 55); border-radius: 24px;"
        " font-size: 22px; font-weight: 600; }"
        "QPushButton:hover { background: rgba(44, 56, 82, 220);"
        " border-color: rgba(255, 255, 255, 100); }"
        "QPushButton:pressed { background: rgba(34, 211, 238, 210);"
        " color: #08111C; }");

    m_synthButton = new QPushButton(QStringLiteral("透明叠加"), this);
    m_synthButton->setCheckable(true);
    m_synthButton->setFocusPolicy(Qt::NoFocus);
    /* Sized for the four-character label: the CJK fallback's advance is
     * ~0.85 em, so 18 px leaves room for all four rather than eliding. */
    m_synthButton->setFixedSize(120, 46);
    m_synthButton->setStyleSheet(
        overlayStyle
        + QStringLiteral("QPushButton { font-size: 18px; }"
                         "QPushButton:checked { background: #22D3EE;"
                         " color: #08111C; border-color: transparent;"
                         " font-weight: 600; }"));

    m_volumeUp = new OverlayButton(QStringLiteral("+"), 48, this);
    m_volumeDown = new OverlayButton(QStringLiteral("-"), 48, this);

    OverlayButton *back = new OverlayButton(QString(), 40, this);
    back->setGlyph(PathIcon::Back);
    m_backButton = back;

    // Dedicated audio player strip: progress row above the transport keys.
    // The pieces are page children, not an overlay container, otherwise the
    // container would swallow clicks meant for the back/volume keys.
    m_audioProgress = new VideoProgressBar(this);
    m_audioProgress->setEnabled(false);
    // Audio scrub: only the label follows the finger; the player is seeked
    // once when the gesture ends.
    m_audioProgress->setDragHandler([this](qreal ratio) {
        const qint64 duration = m_video->duration();
        if (duration > 0)
            m_audioPosLabel->setText(
                format_play_time(static_cast<qint64>(duration * ratio)));
    });
    m_audioProgress->setSeekHandler([this](qreal ratio) {
        commitSeek(ratio);
    });
    m_audioProgress->setDragStateHandler([this](bool dragging) {
        m_scrubbing = dragging;
        if (dragging)
            m_audioTimer.stop();
        else if (m_video->isPlaying())
            m_audioTimer.start();
    });

    m_audioPosLabel = new QLabel(QStringLiteral("00:00"), this);
    m_audioDurLabel = new QLabel(QStringLiteral("00:00"), this);
    QFont audioTimeFont = m_audioPosLabel->font();
    audioTimeFont.setPixelSize(13);
    m_audioPosLabel->setFont(audioTimeFont);
    m_audioPosLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_audioDurLabel->setFont(audioTimeFont);
    m_audioDurLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);

    m_audioPlay = new PlayButton(56, this);

    OverlayButton *prev = new OverlayButton(QString(), 44, this);
    prev->setGlyph(PathIcon::ChevronLeft);
    m_prevButton = prev;

    OverlayButton *next = new OverlayButton(QString(), 44, this);
    next->setGlyph(PathIcon::ChevronRight);
    m_nextButton = next;

    m_volumeSlider = new VideoProgressBar(this);
    const std::function<void(qreal)> setVolumeFromRatio = [this](qreal ratio) {
        setVolume(qRound(ratio * 100.0));
    };
    m_volumeSlider->setDragHandler(setVolumeFromRatio);
    m_volumeSlider->setSeekHandler(setVolumeFromRatio);

    m_volumeLabel = new QLabel(QStringLiteral("80%"), this);
    QFont volumeLabelFont = m_volumeLabel->font();
    volumeLabelFont.setPixelSize(13);
    m_volumeLabel->setFont(volumeLabelFont);
    m_volumeLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);

    m_volumePopupTimer.setSingleShot(true);
    m_volumePopupTimer.setInterval(1500);
    connect(&m_volumePopupTimer, &QTimer::timeout, this, [this]() {
        m_volumePopup = false;
        update();
    });

    /* 20 fps, matching the spectrum table's own frame rate: slower and the
     * bars visibly step, faster and the same frame is redrawn. */
    m_audioTimer.setInterval(50);
    connect(&m_audioTimer, &QTimer::timeout, this, [this]() {
        // Entrance sweep: about a second at this rate.
        if (m_spectrumIntro < 1.0)
            m_spectrumIntro = qMin(1.0, m_spectrumIntro + 0.05);
        update();
    });

    connect(m_playButton, &QPushButton::clicked,
            this, &VideoPage::togglePlayback);
    connect(m_synthButton, &QPushButton::toggled, this, [this](bool on) {
        m_synthTest = on;
        update();
    });
    connect(m_volumeUp, &QPushButton::clicked, this, [this]() {
        changeVolume(10);
    });
    connect(m_volumeDown, &QPushButton::clicked, this, [this]() {
        changeVolume(-10);
    });
    connect(m_backButton, &QPushButton::clicked, this, &VideoPage::showList);
    connect(m_audioPlay, &QPushButton::clicked,
            this, &VideoPage::togglePlayback);
    connect(m_prevButton, &QPushButton::clicked,
            this, &VideoPage::restartPlayback);
    connect(m_nextButton, &QPushButton::clicked,
            this, &VideoPage::restartPlayback);

    connect(m_video, &VideoService::ready, this, [this]() {
        m_failed = false;
        setPlaybackEnabled(true);
        if (m_video->duration() > 0)
            updatePosition(0);
        update();
    });
    connect(m_video, &VideoService::stateChanged,
            this, &VideoPage::updatePlayState);
    connect(m_video, &VideoService::positionChanged,
            this, &VideoPage::updatePosition);
    connect(m_video, &VideoService::finished, this, [this]() {
        // Fallback only: the loop normally restarts in updatePosition()
        // before PLAYBACK_COMPLETED is reached.
        m_finished = true;
        update();
    });
    connect(m_video, &VideoService::error, this, [this](const QString &message) {
        qWarning() << "[VideoPage] error handled:" << message
                   << "mode=" << int(m_mode)
                   << "attempt=" << m_restartAttempts;

        // The first open after a fresh process start tends to trip the
        // decoder's per-slice wait budget while the system is still cold;
        // a retry a moment later goes through. Retry a few times with a
        // wide enough gap for the system to settle.
        if (m_mode != Mode::List && m_restartAttempts < 3) {
            m_restartAttempts++;
            qInfo() << "[VideoPage] retry open #" << m_restartAttempts;
            QTimer::singleShot(800, this, [this]() {
                if (m_mode == Mode::List)
                    return;

                m_video->close();
                m_failed = false;
                m_finished = false;
                ensureOpen();
                update();
            });
            return;
        }

        m_failed = true;
        setPlaybackEnabled(false);
        update();
    });
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged,
            this, [this]() { update(); });

    setVolume(m_volume);
    loadSpectrum();
    showList();
}

QString VideoPage::title() const
{
    return QStringLiteral("影音中心");
}

QRect VideoPage::videoRect() const
{
    return alignedPageRect();
}

QRect VideoPage::globalVideoRect() const
{
    return globalAlignedRect();
}

QString VideoPage::mediaPath() const
{
    const QByteArray override = qgetenv("AIC_QT5_DEMO_VIDEO");
    if (!override.isEmpty())
        return QString::fromLocal8Bit(override);

    return appDir() + QStringLiteral("/media/demo.mp4");
}

QString VideoPage::audioPath() const
{
    const QByteArray override = qgetenv("AIC_QT5_DEMO_AUDIO");
    if (!override.isEmpty())
        return QString::fromLocal8Bit(override);

    return appDir() + QStringLiteral("/media/practice.mp3");
}

void VideoPage::loadSpectrum()
{
    if (!m_spectrum.isEmpty())
        return;

    QFile file(appDir() + QStringLiteral("/media/practice.spectrum"));
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning() << "[VideoPage] no spectrum table; the bars stay flat";
        return;
    }

    const QByteArray blob = file.readAll();
    if (blob.size() < 12 || memcmp(blob.constData(), "SPCT", 4) != 0) {
        qWarning() << "[VideoPage] spectrum table is not SPCT";
        return;
    }

    const uchar *h = reinterpret_cast<const uchar *>(blob.constData());
    const int bands = h[4] | (h[5] << 8);
    const int fps = h[6] | (h[7] << 8);
    const int frames = h[8] | (h[9] << 8) | (h[10] << 16) | (h[11] << 24);
    if (bands != kSpectrumBars || fps <= 0 || frames <= 0
            || blob.size() < 12 + qint64(frames) * bands) {
        qWarning() << "[VideoPage] spectrum table does not match the display";
        return;
    }

    m_spectrum = blob.mid(12);
    m_spectrumFrames = frames;
    m_spectrumFps = fps;
}

void VideoPage::ensureOpen()
{
    if (m_mode == Mode::List || m_video->isOpen() || m_failed)
        return;

    const QString path = m_mode == Mode::Audio ? audioPath() : mediaPath();

    if (!QFile::exists(path)) {
        m_failed = true;
        setPlaybackEnabled(false);
        qWarning() << "media file not found:" << path;
        update();
        return;
    }

    // Audio files carry no video stream; the display rect only applies to
    // the video layer.
    const bool opened = m_mode == Mode::Audio
                            ? m_video->open(path, QRect())
                            : m_video->open(path, globalVideoRect());
    if (!opened) {
        m_failed = true;
        update();
        return;
    }

    // Playback starts once the asynchronous prepare reports the format;
    // a network stream can take a while and must not block the UI.
    setPlaybackEnabled(!m_video->isPreparing());
    setVolume(m_volume);
    update();
}

void VideoPage::preloadThumbnails()
{
    if (!m_thumbCache.isEmpty())
        return;

    // Called before the player opens. Decoding these JPEGs while VE is
    // streaming -- at any point, even well after start -- starves the
    // decoder and trips its per-slice wait budget. Doing it here keeps
    // every decode outside the playback window; the entries are scaled
    // once so scrubbing only has to blit them.
    for (int i = 0; i < 64; ++i) {
        const QString path = QStringLiteral("%1/media/thumbs/thumb_%2.jpg")
                                 .arg(appDir())
                                 .arg(i, 2, 10, QLatin1Char('0'));
        if (!QFile::exists(path))
            break;
        const QImage image(path);
        if (image.isNull())
            break;
        m_thumbCache.append(image.scaled(420, 236,
                                         Qt::IgnoreAspectRatio,
                                         Qt::FastTransformation));
    }
}

void VideoPage::enterMode(Mode mode)
{
    if (m_mode == mode)
        return;

    m_mode = mode;
    m_video->close();
    m_audioTimer.stop();
    m_scrubbing = false;
    m_previewActive = false;
    m_thumbIndex = -1;
    m_previewThumb = QImage();
    m_seekTarget = -1;
    m_restartAttempts = 0;
    m_failed = false;
    m_finished = false;
    m_playButton->setEnabled(true);
    m_progressBar->setProgress(0.0);
    m_progressBar->setEnabled(false);
    m_timeLabel->setText(QStringLiteral("00:00 / 00:00"));
    m_audioProgress->setProgress(0.0);
    m_audioProgress->setEnabled(false);
    m_audioPosLabel->setText(QStringLiteral("00:00"));
    m_audioDurLabel->setText(QStringLiteral("00:00"));

    updateControlsVisibility();

    // Replay the band ring's entrance every time a page is opened.
    m_spectrumIntro = 0.0;

    // Decode the scrub storyboard before the player opens: doing it any
    // later overlaps VE streaming and can trip a decoder timeout.
    if (mode == Mode::Video)
        preloadThumbnails();

    // Defer opening for a moment: creating the video layer while the
    // click/press repaint is still flushing the UI layer can collide on
    // the shared display output.
    QTimer::singleShot(400, this, [this, mode]() {
        if (m_mode == mode)
            ensureOpen();
    });
    update();
}

void VideoPage::showList()
{
    m_mode = Mode::List;
    m_video->close();
    m_scrubbing = false;
    m_previewActive = false;
    m_thumbIndex = -1;
    m_previewThumb = QImage();
    m_seekTarget = -1;
    m_restartAttempts = 0;
    m_failed = false;
    m_finished = false;
    m_volumePopup = false;
    m_volumePopupTimer.stop();
    m_audioTimer.stop();
    m_playButton->setEnabled(true);
    m_progressBar->setProgress(0.0);
    m_progressBar->setEnabled(false);
    m_timeLabel->setText(QStringLiteral("00:00 / 00:00"));
    m_audioProgress->setProgress(0.0);
    m_audioProgress->setEnabled(false);
    m_audioPosLabel->setText(QStringLiteral("00:00"));
    m_audioDurLabel->setText(QStringLiteral("00:00"));

    updateControlsVisibility();
    update();
}

void VideoPage::updateControlsVisibility()
{
    const bool playback = m_mode != Mode::List;
    const bool video = m_mode == Mode::Video;
    const bool audio = m_mode == Mode::Audio;

    m_controls->setVisible(video);
    m_audioProgress->setVisible(audio);
    m_audioPosLabel->setVisible(audio);
    m_audioDurLabel->setVisible(audio);
    m_audioPlay->setVisible(audio);
    m_prevButton->setVisible(audio);
    m_nextButton->setVisible(audio);
    m_backButton->setVisible(playback);
    m_volumeUp->setVisible(playback);
    m_volumeDown->setVisible(playback);
    m_volumeSlider->setVisible(audio);
    m_volumeLabel->setVisible(audio);
    m_synthButton->setVisible(video);

    layoutOverlays();
}

void VideoPage::layoutOverlays()
{
    const QRect video = videoRect();

    if (!m_controls || !m_synthButton)
        return;

    m_controls->setGeometry(video.left() + 12,
                            video.bottom() - 68,
                            video.width() - 24, 64);

    if (m_audioProgress) {
        // Progress row above the transport keys.
        const int barW = qMin(600, video.width() - 240);
        const int barX = video.center().x() - barW / 2;
        const int barY = video.bottom() - 114;
        m_audioProgress->setGeometry(barX, barY, barW, 28);
        m_audioPosLabel->setGeometry(barX - 78, barY - 2, 70, 24);
        m_audioDurLabel->setGeometry(barX + barW + 8, barY - 2, 70, 24);

        const int playSize = 56;
        const int smallSize = 44;
        const int rowY = video.bottom() - 78;
        const int cx = video.center().x();
        m_audioPlay->setGeometry(cx - playSize / 2, rowY, playSize, playSize);
        m_prevButton->setGeometry(cx - playSize / 2 - 24 - smallSize,
                                  rowY + (playSize - smallSize) / 2,
                                  smallSize, smallSize);
        m_nextButton->setGeometry(cx + playSize / 2 + 24,
                                  rowY + (playSize - smallSize) / 2,
                                  smallSize, smallSize);

        // Volume slider to the right of the transport keys, with the
        // readout pinned to the far right edge and close to the bar.
        const int labelW = 56;
        const int volW = 160;
        const int labelX = video.right() - 40 - labelW;
        const int volX = labelX - 8 - volW;
        m_volumeSlider->setGeometry(volX, rowY + (playSize - 24) / 2,
                                    volW, 24);
        m_volumeLabel->setGeometry(labelX, rowY, labelW, playSize);
    }

    m_synthButton->move(video.right() - m_synthButton->width() - 16,
                        video.top() + 14);
    m_backButton->move(video.left() + 16, video.top() + 14);
    m_volumeUp->move(video.left() + 16, video.center().y() - 54);
    m_volumeDown->move(video.left() + 16, video.center().y() + 2);
}

void VideoPage::changeVolume(int delta)
{
    setVolume(m_volume + delta);

    // Show the value for a moment, like a TV OSD.
    m_volumePopup = true;
    m_volumePopupTimer.start();
}

void VideoPage::setVolume(int volume)
{
    m_volume = qBound(0, volume, 100);
    if (m_video->isOpen())
        m_video->setVolume(m_volume);

    m_volumeSlider->setProgress(m_volume / 100.0);
    m_volumeLabel->setText(QStringLiteral("%1%").arg(m_volume));
    update();
}

void VideoPage::onEnter()
{
    ensureOpen();
    if (m_video->isOpen() && !m_video->isPreparing()) {
        if (m_finished) {
            m_video->seek(0);
            m_finished = false;
        }
        m_video->play();
    }
}

void VideoPage::onLeave()
{
    if (m_video->isPlaying())
        m_video->pause();
}

void VideoPage::resizeEvent(QResizeEvent *event)
{
    PageBase::resizeEvent(event);
    layoutOverlays();

    // The window may give the page its real geometry only after the player
    // was opened, so re-apply the video display rect on every resize.
    if (m_mode == Mode::Video && m_video->isOpen())
        m_video->setDispRect(globalVideoRect());
}

QRectF VideoPage::mediaCardRect(int index) const
{
    const qreal cardW = 340.0;
    const qreal cardH = 300.0;
    const qreal gap = 40.0;
    const qreal total = cardW * 2.0 + gap;
    const qreal x = (width() - total) / 2.0 + index * (cardW + gap);
    const qreal y = (height() - cardH) / 2.0;

    return QRectF(x, y, cardW, cardH);
}

int VideoPage::mediaCardAt(const QPoint &pos) const
{
    for (int i = 0; i < 2; i++) {
        if (mediaCardRect(i).contains(pos))
            return i;
    }

    return -1;
}

void VideoPage::mousePressEvent(QMouseEvent *event)
{
    if (m_mode == Mode::List && event->button() == Qt::LeftButton) {
        const int hit = mediaCardAt(event->pos());
        if (hit >= 0) {
            m_pressedCard = hit;
            update();
            return;
        }
    }

    PageBase::mousePressEvent(event);
}

void VideoPage::mouseReleaseEvent(QMouseEvent *event)
{
    if (m_mode == Mode::List && event->button() == Qt::LeftButton) {
        const int hit = mediaCardAt(event->pos());
        const int pressed = m_pressedCard;
        m_pressedCard = -1;
        update();

        if (hit >= 0 && hit == pressed) {
            enterMode(hit == 0 ? Mode::Video : Mode::Audio);
            return;
        }
    }

    PageBase::mouseReleaseEvent(event);
}

void VideoPage::paintEvent(QPaintEvent *)
{
    const Aic::Palette &p = ThemeManager::instance().palette();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    paintBackground(painter);

    const QRect local = videoRect();

    if (m_mode == Mode::List) {
        paintList(painter, local);
        return;
    }

    if (m_mode == Mode::Audio) {
        paintAudio(painter, local);
        return;
    }

    QPainterPath videoPath;
    videoPath.addRect(QRectF(local));

    if (m_failed) {
        painter.fillPath(videoPath, p.card);
        QPen border(p.border);
        border.setWidthF(1.0);
        painter.setPen(border);
        painter.drawPath(videoPath);

        painter.drawPixmap(QPointF(local.center().x() - 24,
                                   local.center().y() - 66),
                           PathIcon::pixmap(PathIcon::Video, 48, p.text3));

        QFont f = font();
        f.setPixelSize(18);
        f.setWeight(QFont::DemiBold);
        painter.setFont(f);
        painter.setPen(p.text1);
        painter.drawText(QRectF(local.left(), local.center().y() - 4,
                                local.width(), 28),
                         Qt::AlignCenter,
                         QStringLiteral("视频不可用"));

        f.setPixelSize(13);
        f.setWeight(QFont::Normal);
        painter.setFont(f);
        painter.setPen(p.text2);
        painter.drawText(QRectF(local.left(), local.center().y() + 28,
                                local.width(), 24),
                         Qt::AlignCenter,
                         QStringLiteral("请确认 mpp_disp_server 已启动，"
                                        "且 media/demo.mp4 存在"));
        return;
    }

    if (!m_video->isOpen()) {
        painter.fillPath(videoPath, p.card);
        painter.setPen(p.text2);
        painter.drawText(local, Qt::AlignCenter, QStringLiteral("正在准备视频…"));
        return;
    }

    // Punch the video rectangle out of the UI layer so the mpp_disp
    // video layer below it becomes visible.
    paint_layer_hole(painter, QRectF(local), p.border);

    // Badge stays above the video: this is the UI layer.
    const QString badge = QStringLiteral("MPP HARDWARE");
    QFont badgeFont = font();
    badgeFont.setPixelSize(11);
    badgeFont.setBold(true);
    const QFontMetrics fm(badgeFont);
    const int bw = fm.width(badge) + 18;
    const QRectF badgeRect(local.left() + 66, local.top() + 22, bw, 24);
    QPainterPath badgePath;
    badgePath.addRoundedRect(badgeRect, 12, 12);
    QColor badgeBg = p.accent;
    badgeBg.setAlpha(220);
    painter.fillPath(badgePath, badgeBg);
    painter.setFont(badgeFont);
    painter.setPen(p.ink);
    painter.drawText(badgeRect, Qt::AlignCenter, badge);

    if (m_previewActive)
        paintScrubPreview(painter, local);

    if (m_synthTest)
        paintSynthProbes(painter, local);

    paintVolumeOsd(painter, local);
}

void VideoPage::paintList(QPainter &painter, const QRect &local)
{
    const Aic::Palette &p = ThemeManager::instance().palette();

    QFont headingFont = font();
    headingFont.setPixelSize(18);
    headingFont.setWeight(QFont::DemiBold);
    painter.setFont(headingFont);
    painter.setPen(p.text1);
    painter.drawText(QRectF(local.left() + 24, local.top() + 18,
                            local.width() - 48, 26),
                     Qt::AlignLeft | Qt::AlignVCenter,
                     QStringLiteral("选择播放内容"));

    struct CardDef {
        PathIcon::Icon icon;
        const char *title;
        const char *subtitle;
        QColor accent;
    };
    const CardDef cards[2] = {
        { PathIcon::Video, "视频", "H.264 1080p 硬解与图层合成", p.accent2 },
        { PathIcon::Volume, "音频", "MP3 解码与音量调节", p.accent },
    };

    for (int i = 0; i < 2; i++) {
        const QRectF card = mediaCardRect(i);
        const bool pressed = (m_pressedCard == i);
        const QColor &accent = cards[i].accent;

        QPainterPath path;
        path.addRoundedRect(card, 26, 26);

        // Glass body: an entry card carries its own gradient rather than
        // the flat card colour.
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

        // Accent glow in the top-right corner.
        QColor glow = accent;
        glow.setAlpha(52);
        QRadialGradient radial(card.topRight() + QPointF(-36, 24), 220);
        radial.setColorAt(0.0, glow);
        glow.setAlpha(0);
        radial.setColorAt(1.0, glow);
        painter.fillRect(card, radial);

        // Soft light along the top edge.
        QLinearGradient topLight(card.topLeft(),
                                 QPointF(card.left(), card.top() + 90));
        QColor light(255, 255, 255, 14);
        topLight.setColorAt(0.0, light);
        light.setAlpha(0);
        topLight.setColorAt(1.0, light);
        painter.fillRect(QRectF(card.left(), card.top(), card.width(), 90),
                         topLight);
        painter.restore();

        QPen border(QColor(255, 255, 255, pressed ? 96 : 42));
        border.setWidthF(1.0);
        painter.setPen(border);
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(path);

        // Icon tile.
        const QRectF tile(card.left() + 28, card.top() + 28, 76, 76);
        QPainterPath tilePath;
        tilePath.addRoundedRect(tile, 22, 22);
        QLinearGradient tileBg(tile.topLeft(), tile.bottomRight());
        tileBg.setColorAt(0.0, accent);
        tileBg.setColorAt(1.0, accent.darker(160));
        painter.fillPath(tilePath, tileBg);

        const QRectF glyph(tile.center().x() - 20, tile.center().y() - 20,
                           40, 40);
        painter.drawPixmap(glyph.topLeft(),
                           PathIcon::pixmap(cards[i].icon, 40, p.ink));

        // Title and subtitle.
        QFont titleFont = font();
        titleFont.setPixelSize(26);
        titleFont.setWeight(QFont::DemiBold);
        painter.setFont(titleFont);
        painter.setPen(p.text1);
        painter.drawText(QRectF(card.left() + 28, card.top() + 132,
                                card.width() - 56, 36),
                         Qt::AlignLeft | Qt::AlignVCenter,
                         QString::fromUtf8(cards[i].title));

        QFont subFont = font();
        subFont.setPixelSize(13);
        painter.setFont(subFont);
        painter.setPen(p.text2);
        painter.drawText(QRectF(card.left() + 28, card.top() + 172,
                                card.width() - 56, 22),
                         Qt::AlignLeft | Qt::AlignVCenter,
                         QString::fromUtf8(cards[i].subtitle));

        // Divider and footer.
        QPen divider(QColor(255, 255, 255, 26));
        painter.setPen(divider);
        painter.drawLine(QPointF(card.left() + 28, card.bottom() - 64),
                         QPointF(card.right() - 28, card.bottom() - 64));

        painter.drawPixmap(QPointF(card.right() - 46, card.bottom() - 48),
                           PathIcon::pixmap(PathIcon::ChevronRight, 18,
                                            accent));
    }
}

void VideoPage::paintAudio(QPainter &painter, const QRect &local)
{
    const Aic::Palette &p = ThemeManager::instance().palette();

    if (m_failed) {
        QFont f = font();
        f.setPixelSize(18);
        f.setWeight(QFont::DemiBold);
        painter.setFont(f);
        painter.setPen(p.text1);
        painter.drawText(local, Qt::AlignCenter, QStringLiteral("音频不可用"));
        return;
    }

    if (!m_video->isOpen()) {
        painter.setPen(p.text2);
        painter.drawText(local, Qt::AlignCenter,
                         QStringLiteral("正在准备音频…"));
        return;
    }

    // Circular cover on the left, spectrum on the right.
    const int side = 300;
    const QRectF coverRect(local.left() + 110.0, local.top() + 64.0,
                           side, side);

    QColor halo = p.accent;
    halo.setAlpha(24);
    painter.setPen(Qt::NoPen);
    painter.setBrush(halo);
    painter.drawEllipse(coverRect.center(), side * 0.62, side * 0.62);

    const QPixmap cover = audioCover();
    if (!cover.isNull())
        painter.drawPixmap(coverRect.topLeft(), cover);

    QPen ring(p.border);
    ring.setWidthF(1.0);
    painter.setPen(ring);
    painter.setBrush(Qt::NoBrush);
    painter.drawEllipse(coverRect.adjusted(0.5, 0.5, -0.5, -0.5));

    /* Right column: title, stream facts and the spectrum.  The spectrum
     * is spaced off the cover's halo rather than its rect: the halo is
     * what reads as the cover's edge, and it reaches 0.62 of the side
     * beyond the rect. */
    const qreal rightLeft = coverRect.center().x() + side * 0.62 + 56.0;
    const qreal rightWidth = local.right() - 24.0 - rightLeft;

    QFont titleFont = font();
    titleFont.setPixelSize(32);
    titleFont.setWeight(QFont::DemiBold);
    painter.setFont(titleFont);
    painter.setPen(p.text1);
    painter.drawText(QRectF(rightLeft, coverRect.top() + 16,
                            rightWidth, 42),
                     Qt::AlignLeft | Qt::AlignVCenter,
                     QStringLiteral("练习曲"));

    QFont infoFont = font();
    infoFont.setPixelSize(13);
    painter.setFont(infoFont);
    painter.setPen(p.text2);
    painter.drawText(QRectF(rightLeft, coverRect.top() + 64,
                            rightWidth, 22),
                     Qt::AlignLeft | Qt::AlignVCenter,
                     QStringLiteral("MP3 · 128 kbps · 44.1 kHz · MPP 解码"));

    paintSpectrum(painter,
                  QRectF(rightLeft, coverRect.top() + 110.0,
                         rightWidth, coverRect.height() - 110.0));
}

void VideoPage::paintSpectrum(QPainter &painter, const QRectF &area)
{
    const Aic::Palette &p = ThemeManager::instance().palette();
    if (m_spectrum.isEmpty())
        return;

    const int bars = kSpectrumBars;
    const qreal barW = 8.0;
    const qreal barGap = 8.0;
    const qreal total = bars * barW + (bars - 1) * barGap;
    const qreal left = area.left() + (area.width() - total) / 2.0;
    const qreal baseY = area.bottom() - 10.0;
    const qreal maxH = qMax<qreal>(24.0, area.height() - 24.0);
    const qreal fade = m_video->isPlaying() ? 1.0 : 0.3;
    /* Eased entrance: the bars rise out of the baseline. */
    const qreal grow = 1.0 - qPow(1.0 - m_spectrumIntro, 3.0);

    // Glowing baseline: bright in the middle, fading towards both ends.
    QLinearGradient baseline(left, 0, left + total, 0);
    QColor edge = p.accent;
    edge.setAlpha(10);
    QColor mid = p.accent;
    mid.setAlpha(90);
    baseline.setColorAt(0.0, edge);
    baseline.setColorAt(0.5, mid);
    baseline.setColorAt(1.0, edge);
    painter.setPen(Qt::NoPen);
    painter.setBrush(baseline);
    painter.drawRoundedRect(QRectF(left, baseY + 1.5, total, 1.5), 0.75, 0.75);

    /* Offline band table, stepped by the playback position.  The analysis
     * is done ahead of time because the player exposes no PCM tap; see
     * tools/gen_spectrum.c for how the table is produced. */
    const int frame = qBound(0, int(m_video->position() * m_spectrumFps / 1000),
                             m_spectrumFrames - 1);
    const uchar *row = reinterpret_cast<const uchar *>(m_spectrum.constData())
                       + qint64(frame) * kSpectrumBars;

    for (int i = 0; i < bars; i++) {
        /* Fast attack, slow release: a bar snaps up with the music and
         * eases back down, which is what makes an analyser readable
         * instead of flickering. */
        qreal &level = m_spectrumLevels[i];
        const qreal target = row[i] / 255.0;
        level = target > level ? target : level + (target - level) * 0.30;
        m_spectrumPeaks[i] = qMax(level, m_spectrumPeaks[i] - 0.012);

        const qreal lit = level * fade * grow;
        const qreal h = 8.0 + maxH * lit;
        const qreal x = left + i * (barW + barGap);
        const qreal top = baseY - h;

        // Reflection under the baseline.
        const qreal reflH = h * 0.35;
        QLinearGradient refl(QPointF(x, baseY + 3.0),
                             QPointF(x, baseY + 3.0 + reflH));
        QColor reflTop = p.accent;
        reflTop.setAlpha(52);
        QColor reflBottom = p.accent;
        reflBottom.setAlpha(0);
        refl.setColorAt(0.0, reflTop);
        refl.setColorAt(1.0, reflBottom);
        painter.setBrush(refl);
        painter.drawRoundedRect(QRectF(x, baseY + 3.0, barW, reflH),
                                barW / 2.0, barW / 2.0);

        /* Main bar: bright accent at the top, purple tail at the base.
         * Every bar carries the same gradient -- the colour is the
         * meter's, not the band's. */
        QLinearGradient grad(QPointF(x, top), QPointF(x, baseY));
        grad.setColorAt(0.0, p.accent);
        grad.setColorAt(0.65, p.accent);
        QColor tail = p.accent2;
        tail.setAlpha(160);
        grad.setColorAt(1.0, tail);
        painter.setBrush(grad);
        painter.drawRoundedRect(QRectF(x, top, barW, h), barW / 2.0, barW / 2.0);

        // Peak cap.
        const qreal peakY = baseY
                - (8.0 + maxH * m_spectrumPeaks[i] * fade * grow);
        QColor peak = p.text1;
        peak.setAlpha(160);
        painter.setBrush(peak);
        painter.drawRoundedRect(QRectF(x, peakY - 3.0, barW, 2.5),
                                1.25, 1.25);
    }
}

void VideoPage::paintScrubPreview(QPainter &painter, const QRect &local)
{
    // Dim the still-playing video and float the target keyframe card.
    painter.fillRect(local, QColor(0, 0, 0, 70));

    const int cardW = 420;
    const int cardH = 236;
    const QRectF card(local.center().x() - cardW / 2.0,
                      local.center().y() - cardH / 2.0 - 12.0,
                      cardW, cardH);

    if (!m_previewThumb.isNull()) {
        painter.save();
        QPainterPath clip;
        clip.addRoundedRect(card, 14, 14);
        painter.setClipPath(clip);
        painter.drawImage(card, m_previewThumb);
        painter.restore();
    } else {
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(20, 28, 44, 200));
        painter.drawRoundedRect(card, 14, 14);
    }

    QPen border(QColor(255, 255, 255, 60));
    border.setWidthF(1.0);
    painter.setPen(border);
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(card, 14, 14);

    QFont timeFont = font();
    timeFont.setPixelSize(30);
    timeFont.setWeight(QFont::Bold);
    painter.setFont(timeFont);
    painter.setPen(QColor(255, 255, 255, 240));
    painter.drawText(QRectF(local.left(), card.bottom() + 16,
                            local.width(), 42),
                     Qt::AlignCenter,
                     QStringLiteral("%1 / %2")
                         .arg(format_play_time(m_previewTime),
                              format_play_time(m_video->duration())));
}

void VideoPage::paintVolumeOsd(QPainter &painter, const QRect &local)
{
    // Big and centred while adjusting, like a TV OSD.
    if (m_volumePopup)
        draw_volume_osd(painter, local, m_volume);
}

QPixmap VideoPage::audioCover()
{
    if (!m_audioCover.isNull())
        return m_audioCover;

    const QPixmap source(appDir() + QStringLiteral("/media/gallery5.jpg"));
    if (source.isNull())
        return QPixmap();

    const int side = 300;
    const QPixmap scaled = source.scaled(side, side,
                                         Qt::KeepAspectRatioByExpanding,
                                         Qt::SmoothTransformation);
    // The aicdisplay QPixmap has no paint engine, so cut the circle on a
    // QImage and convert once.
    QImage cover(side, side, QImage::Format_ARGB32_Premultiplied);
    cover.fill(Qt::transparent);

    QPainter painter(&cover);
    painter.setRenderHint(QPainter::Antialiasing, true);
    QPainterPath clip;
    clip.addEllipse(QRectF(0, 0, side, side));
    painter.setClipPath(clip);
    painter.drawPixmap((side - scaled.width()) / 2,
                       (side - scaled.height()) / 2, scaled);
    painter.end();

    m_audioCover = QPixmap::fromImage(cover);
    return m_audioCover;
}

void VideoPage::paintSynthProbes(QPainter &painter, const QRect &video)
{
    // UI-layer alpha probes composited over the video layer below, kept
    // below the top badge and above the volume keys.
    const int margin = 20;
    const int gap = 14;
    const int probeH = 92;
    const int top = video.top() + 80;
    const int probeW = (video.width() - margin * 2 - gap * 3) / 4;
    if (probeW <= 0)
        return;

    static const char *kNames[4] = {
        "opaque", "black 128", "red 128", "alpha 255->0",
    };

    for (int i = 0; i < 4; i++) {
        const QRect probe(video.left() + margin + i * (probeW + gap), top,
                          probeW, probeH);
        switch (i) {
        case 0:
            painter.fillRect(probe, QColor(0, 64, 200));
            break;
        case 1:
            painter.fillRect(probe, QColor(0, 0, 0, 128));
            break;
        case 2:
            painter.fillRect(probe, QColor(255, 0, 0, 128));
            break;
        default: {
            QLinearGradient ramp(QPointF(probe.left(), probe.top()),
                                 QPointF(probe.left(), probe.bottom()));
            ramp.setColorAt(0.0, QColor(0, 200, 0, 255));
            ramp.setColorAt(1.0, QColor(0, 200, 0, 0));
            painter.fillRect(probe, ramp);
            break;
        }
        }

        QFont labelFont = font();
        labelFont.setPixelSize(11);
        painter.setFont(labelFont);
        painter.setPen(QColor(255, 255, 255, 210));
        painter.drawText(QRect(probe.left(), probe.bottom() + 6,
                               probe.width(), 18),
                         Qt::AlignLeft | Qt::AlignVCenter,
                         QString::fromLatin1(kNames[i]));
    }

    QFont titleFont = font();
    titleFont.setPixelSize(12);
    painter.setFont(titleFont);
    painter.setPen(QColor(255, 255, 255, 210));
    painter.drawText(QRect(video.left() + margin, top + probeH + 28,
                           video.width() - margin * 2, 20),
                     Qt::AlignLeft | Qt::AlignVCenter,
                     QStringLiteral("UI alpha over the video layer"));
}

void VideoPage::commitSeek(qreal ratio)
{
    if (m_video->isOpen() && m_video->duration() > 0) {
        m_seekTarget = static_cast<qint64>(m_video->duration() * ratio);
        m_video->seek(m_seekTarget);
        m_finished = false;
        m_videoSeekClock.restart();
    }
}

void VideoPage::setPlaybackEnabled(bool enabled)
{
    m_playButton->setEnabled(enabled);
    m_progressBar->setEnabled(enabled);
    m_audioProgress->setEnabled(enabled);
}

void VideoPage::togglePlayback()
{
    if (m_failed)
        return;

    ensureOpen();
    if (!m_video->isOpen())
        return;

    if (m_finished) {
        m_video->seek(0);
        m_finished = false;
        m_progressBar->setProgress(0.0);
        m_video->play();
        return;
    }

    m_video->toggle();
}

void VideoPage::restartPlayback()
{
    if (m_mode != Mode::Audio || !m_video->isOpen())
        return;

    // The demo playlist holds a single track, so both transport keys
    // restart it from the beginning.
    m_finished = false;
    m_video->seek(0);
    m_audioProgress->setProgress(0.0);
    m_audioPosLabel->setText(format_play_time(0));
    m_video->play();
}

void VideoPage::updatePlayState(bool playing)
{
    m_playButton->setPlaying(playing);
    m_audioPlay->setPlaying(playing);

    // The spectrum bars only animate while audio is playing.
    if (m_mode == Mode::Audio && playing)
        m_audioTimer.start();
    else
        m_audioTimer.stop();

    update();
}

void VideoPage::updatePosition(qint64 position)
{
    // While the user scrubs, the labels follow the finger, not the player.
    if (m_scrubbing)
        return;

    // While a seek is settling, the renderer still reports the pre-seek
    // position for a moment. Dropping those samples keeps the progress bar
    // from jumping backwards and then forwards again.
    if (m_seekTarget >= 0) {
        const bool caughtUp = qAbs(position - m_seekTarget) <= 1500;
        const bool timedOut = !m_videoSeekClock.isValid() ||
                              m_videoSeekClock.elapsed() > 2000;
        if (!caughtUp && !timedOut)
            return;
        m_seekTarget = -1;
    }

    const qint64 duration = m_video->duration();

    // Healthy playback for a couple of seconds resets the retry budget.
    if (position > 2000)
        m_restartAttempts = 0;

    // Restart the clip shortly before it ends, while the player is still
    // in PLAYING: seeking or closing from PLAYBACK_COMPLETED triggers a
    // decoder error on the recent middleware.
    if (duration > 0 && position >= duration - 400 &&
        (!m_loopClock.isValid() || m_loopClock.elapsed() > 2000)) {
        qInfo() << "[VideoPage] loop restart at" << position;
        m_loopClock.restart();
        m_finished = false;
        m_seekTarget = -1;
        m_video->seek(0);
        m_progressBar->setProgress(0.0);
        m_audioProgress->setProgress(0.0);
    }

    // The position callback fires at the audio frame rate (~45 Hz). Repainting
    // on every callback steals DDR bandwidth from the video decoder; the
    // first refresh also lands right where the stream has its heaviest
    // slice, which is enough to push VE past its per-slice wait budget.
    // The player keeps its own cadence; the UI redraws once a second.
    if (m_uiUpdateClock.isValid() && m_uiUpdateClock.elapsed() < 1000)
        return;
    m_uiUpdateClock.restart();

    if (duration > 0) {
        const qreal ratio = static_cast<qreal>(position) / duration;
        m_progressBar->setProgress(ratio);
        m_audioProgress->setProgress(ratio);
        m_timeLabel->setText(QStringLiteral("%1 / %2")
                                 .arg(format_play_time(position),
                                      format_play_time(duration)));
        m_audioPosLabel->setText(format_play_time(position));
        m_audioDurLabel->setText(format_play_time(duration));
    }
}

