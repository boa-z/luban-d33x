/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AIC_VIDEOPAGE_H
#define AIC_VIDEOPAGE_H

#include <QElapsedTimer>
#include <QImage>
#include <QPixmap>
#include <QRect>
#include <QTimer>
#include <QVector>

#include "pagebase.h"

class QLabel;
class QMouseEvent;
class QPainter;
class QPushButton;
class QWidget;
class PlayButton;
class VideoService;
class VideoProgressBar;

class VideoPage : public PageBase
{
    Q_OBJECT

public:
    explicit VideoPage(QWidget *parent = nullptr);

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
        Video,
        Audio,
    };

    static constexpr int kSpectrumBars = 26;
    static constexpr int kThumbIntervalMs = 2000;

    /* Reads media/practice.spectrum: the offline band table that backs the
     * audio page's spectrum (see tools/gen_spectrum.c). */
    void loadSpectrum();

    QRect videoRect() const;
    QRect globalVideoRect() const;
    QRectF mediaCardRect(int index) const;
    int mediaCardAt(const QPoint &pos) const;
    QString mediaPath() const;
    QString audioPath() const;
    void ensureOpen();
    void preloadThumbnails();
    void enterMode(Mode mode);
    void showList();
    void updateControlsVisibility();
    void layoutOverlays();
    void togglePlayback();
    void restartPlayback();
    void commitSeek(qreal ratio);
    void setPlaybackEnabled(bool enabled);
    void updatePlayState(bool playing);
    void updatePosition(qint64 position);
    void changeVolume(int delta);
    void setVolume(int volume);
    QPixmap audioCover();
    void paintList(QPainter &painter, const QRect &local);
    void paintAudio(QPainter &painter, const QRect &local);
    void paintScrubPreview(QPainter &painter, const QRect &local);
    void paintSpectrum(QPainter &painter, const QRectF &area);
    void paintVolumeOsd(QPainter &painter, const QRect &local);
    void paintSynthProbes(QPainter &painter, const QRect &video);

    Mode m_mode = Mode::List;
    VideoService *m_video = nullptr;
    QWidget *m_controls = nullptr;
    PlayButton *m_playButton = nullptr;
    QLabel *m_timeLabel = nullptr;
    VideoProgressBar *m_progressBar = nullptr;
    QPushButton *m_synthButton = nullptr;
    QPushButton *m_backButton = nullptr;
    QPushButton *m_volumeUp = nullptr;
    QPushButton *m_volumeDown = nullptr;
    VideoProgressBar *m_audioProgress = nullptr;
    QLabel *m_audioPosLabel = nullptr;
    QLabel *m_audioDurLabel = nullptr;
    PlayButton *m_audioPlay = nullptr;
    QPushButton *m_prevButton = nullptr;
    QPushButton *m_nextButton = nullptr;
    VideoProgressBar *m_volumeSlider = nullptr;
    QLabel *m_volumeLabel = nullptr;
    QTimer m_volumePopupTimer;
    QTimer m_audioTimer;
    QElapsedTimer m_videoSeekClock;
    QElapsedTimer m_loopClock;
    QElapsedTimer m_uiUpdateClock;
    QVector<QImage> m_thumbCache;
    QPixmap m_audioCover;
    QImage m_previewThumb;
    qint64 m_previewTime = 0;
    qint64 m_seekTarget = -1;
    int m_thumbIndex = -1;
    bool m_previewActive = false;
    /* Offline spectrum of the bundled track: one byte per band per frame,
     * indexed by playback position.  The player exposes no PCM tap, so the
     * analysis is done ahead of time -- the same approach the SDK's LVGL
     * music demo takes with its pre-rendered spectrum header. */
    QByteArray m_spectrum;
    int m_spectrumFrames = 0;
    int m_spectrumFps = 0;
    /* Display values, smoothed fast-attack / slow-release. */
    qreal m_spectrumLevels[kSpectrumBars] = {};
    qreal m_spectrumPeaks[kSpectrumBars] = {};
    /* Entrance sweep, 0 -> 1: the ring grows out of the cover instead of
     * appearing all at once. */
    qreal m_spectrumIntro = 0.0;
    int m_volume = 80;
    bool m_volumePopup = false;
    int m_pressedCard = -1;
    bool m_scrubbing = false;
    int m_restartAttempts = 0;
    bool m_failed = false;
    bool m_finished = false;
    bool m_synthTest = false;
};

#endif // AIC_VIDEOPAGE_H
