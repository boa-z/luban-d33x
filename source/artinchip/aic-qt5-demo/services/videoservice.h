/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AIC_VIDEOSERVICE_H
#define AIC_VIDEOSERVICE_H

#include <QByteArray>
#include <QMutex>
#include <QObject>
#include <QRect>
#include <QString>
#include <QTimer>

#include <atomic>

struct aic_player;

class VideoService : public QObject
{
    Q_OBJECT

public:
    explicit VideoService(QObject *parent = nullptr);
    ~VideoService() override;

    bool open(const QString &path, const QRect &dispRect);
    void close();
    void setDispRect(const QRect &dispRect);
    void play();
    void pause();
    void toggle();
    void seek(qint64 ms);
    void setVolume(int volume);

    // Hidden second player used by generateThumbnails() below.
    bool openPreview(const QString &path);
    void closePreview();

    // Offline storyboard generation: grabs one JPEG per interval with a
    // single player instance (no concurrent VE use). Returns the number of
    // frames written.
    int generateThumbnails(const QString &path, const QString &outDir,
                           int intervalMs);

    bool isOpen() const { return m_player != nullptr; }
    bool isPlaying() const { return m_playing; }
    bool isPreparing() const { return m_preparing; }
    qint64 duration() const { return m_duration; }
    qint64 position() const { return m_position; }

signals:
    /* The asynchronous prepare finished and playback has started. */
    void ready();
    void stateChanged(bool playing);
    void positionChanged(qint64 positionMs);
    void finished();
    void error(const QString &message);

private:
    static int eventBridge(void *appData, int event, int data1, int data2);
    void handleEvent(int event, int data1, int data2);
    Q_INVOKABLE void finishPrepare();
    Q_INVOKABLE void failPrepare();

    struct aic_player *m_player = nullptr;
    QByteArray m_path;
    qint64 m_duration = 0;
    qint64 m_position = 0;
    int m_width = 0;
    int m_height = 0;
    bool m_playing = false;
    std::atomic_bool m_preparing{false};
    QMutex m_closeMutex;

    struct aic_player *m_preview = nullptr;
    QByteArray m_previewPath;
    std::atomic_bool m_closing{false};
};

#endif // AIC_VIDEOSERVICE_H
