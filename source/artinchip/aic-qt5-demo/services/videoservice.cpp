/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "videoservice.h"

#include <QDebug>

#include <QDir>
#include <QElapsedTimer>

#include <cstring>
#include <unistd.h>

extern "C" {
#include <aic_player.h>
#include <mpp_dec_type.h>
}

VideoService::VideoService(QObject *parent)
    : QObject(parent)
{
}

VideoService::~VideoService()
{
    close();
}

bool VideoService::open(const QString &path, const QRect &dispRect)
{
    close();

    m_path = path.toLocal8Bit();
    m_player = aic_player_create(m_path.data());
    if (!m_player) {
        qWarning() << "[VideoService] create failed";
        emit error(QStringLiteral("无法创建播放器"));
        return false;
    }
    aic_player_set_event_callback(m_player, this, &VideoService::eventBridge);

    setDispRect(dispRect);

    // Prepare asynchronously: on a network stream prepare_sync blocks for
    // seconds inside format detection and freezes the Qt main thread.
    m_preparing = true;
    if (aic_player_prepare_async(m_player) < 0) {
        m_preparing = false;
        qWarning() << "[VideoService] prepare request failed";
        emit error(QStringLiteral("无法解析媒体文件"));
        close();
        return false;
    }
    return true;
}

void VideoService::finishPrepare()
{
    m_preparing = false;

    if (!m_player || m_closing)
        return;

    struct av_media_info info;
    if (aic_player_get_media_info(m_player, &info) == 0) {
        // The middleware reports microseconds; the UI works in milliseconds.
        m_duration = info.duration / 1000;
        m_width = info.video_stream.width;
        m_height = info.video_stream.height;
    }
    if (aic_player_start(m_player) < 0) {
        qWarning() << "[VideoService] start failed";
        emit error(QStringLiteral("播放器启动失败"));
        return;
    }

    m_position = 0;
    m_playing = true;
    emit stateChanged(true);
    emit ready();
}

void VideoService::failPrepare()
{
    if (!m_preparing)
        return;
    m_preparing = false;
    if (m_closing)
        return;
    qWarning() << "[VideoService] format not detected";
    emit error(QStringLiteral("无法解析媒体文件"));
}

void VideoService::setDispRect(const QRect &dispRect)
{
    if (!m_player)
        return;

    struct mpp_rect rect;
    rect.x = dispRect.x();
    rect.y = dispRect.y();
    rect.width = dispRect.width();
    rect.height = dispRect.height();
    aic_player_set_disp_rect(m_player, &rect);
}

void VideoService::close()
{
    QMutexLocker locker(&m_closeMutex);

    closePreview();

    if (!m_player)
        return;

    // Component errors raised while tearing the pipeline down (e.g. in
    // PLAYBACK_COMPLETED) are not user-visible failures; swallow them.
    m_closing = true;
    m_preparing = false;
    aic_player_stop(m_player);
    aic_player_destroy(m_player);
    m_closing = false;
    m_player = nullptr;
    m_playing = false;
    m_position = 0;
    m_duration = 0;
    m_width = 0;
    m_height = 0;
}

void VideoService::play()
{
    if (!m_player || m_closing)
        return;

    // The middleware may report an error when resuming from the ended
    // state, but playback still restarts, so the UI state must follow
    // the intent instead of the return code.
    aic_player_play(m_player);
    m_playing = true;
    emit stateChanged(true);
}

void VideoService::pause()
{
    if (!m_player || m_closing)
        return;

    // Same as play(): the UI state follows the requested state, not the
    // middleware return code.
    aic_player_pause(m_player);
    m_playing = false;
    emit stateChanged(false);
}

void VideoService::toggle()
{
    if (m_playing)
        pause();
    else
        play();
}

void VideoService::seek(qint64 ms)
{
    if (!m_player || m_closing)
        return;

    const s32 ret = aic_player_seek(m_player, static_cast<u64>(ms * 1000));
    if (ret == 0)
        m_position = ms;
}

void VideoService::setVolume(int volume)
{
    if (!m_player)
        return;

    aic_player_set_volum(m_player, qBound(0, volume, 100));
}

bool VideoService::openPreview(const QString &path)
{
    closePreview();

    m_previewPath = path.toLocal8Bit();
    m_preview = aic_player_create(m_previewPath.data());
    if (!m_preview)
        return false;

    // Off-screen 16x16 display rect: the preview player only needs the
    // decoded frames for capture, it must never be shown itself.
    struct mpp_rect rect;
    rect.x = 4000;
    rect.y = 4000;
    rect.width = 16;
    rect.height = 16;
    aic_player_set_disp_rect(m_preview, &rect);

    if (aic_player_prepare_sync(m_preview) < 0) {
        aic_player_destroy(m_preview);
        m_preview = nullptr;
        return false;
    }

    aic_player_set_mute(m_preview);
    aic_player_start(m_preview);
    aic_player_pause(m_preview);
    return true;
}

void VideoService::closePreview()
{
    if (!m_preview)
        return;

    aic_player_stop(m_preview);
    aic_player_destroy(m_preview);
    m_preview = nullptr;
}

int VideoService::generateThumbnails(const QString &path, const QString &outDir,
                                     int intervalMs)
{
    if (!openPreview(path))
        return 0;

    struct av_media_info info;
    qint64 duration = 0;
    if (aic_player_get_media_info(m_preview, &info) == 0)
        duration = info.duration / 1000;

    if (duration <= 0 || intervalMs <= 0) {
        closePreview();
        return 0;
    }

    if (!QDir().mkpath(outDir)) {
        closePreview();
        return 0;
    }

    int count = 0;
    for (qint64 t = 0; t < duration; t += intervalMs, count++) {
        aic_player_seek(m_preview, static_cast<u64>(t * 1000));
        // Give the decoder time to land on the target frame, then grab it.
        usleep(260 * 1000);
        aic_player_pause(m_preview);

        const QString file = QStringLiteral("%1/thumb_%2.jpg")
                                 .arg(outDir)
                                 .arg(count, 2, 10, QLatin1Char('0'));
        QByteArray native = file.toLocal8Bit();
        struct aic_capture_info capture;
        memset(&capture, 0, sizeof(capture));
        capture.file_path = reinterpret_cast<s8 *>(native.data());
        capture.width = 640;
        capture.height = 360;
        capture.quality = 80;

        if (aic_player_capture(m_preview, &capture) != 0) {
            qWarning() << "thumbnail capture failed:" << file;
            break;
        }
    }

    closePreview();
    return count;
}

int VideoService::eventBridge(void *appData, int event, int data1, int data2)
{
    VideoService *self = static_cast<VideoService *>(appData);
    if (self)
        self->handleEvent(event, data1, data2);

    return 0;
}

void VideoService::handleEvent(int event, int data1, int data2)
{
    switch (event) {
    case AIC_PLAYER_EVENT_PLAY_TIME: {
        const qint64 pts = ((static_cast<qint64>(data1) << 32)
                            | static_cast<quint32>(data2)) / 1000;
        m_position = pts;
        emit positionChanged(pts);
        break;
    }
    case AIC_PLAYER_EVENT_DEMUXER_FORMAT_DETECTED:
        /* This callback runs on the player's event thread. Starting and
         * stopping the player must not run concurrently: aic_player_start
         * joins the prepare thread while aic_player_stop may be joining
         * it from the UI thread, which deadlocks. Hop back to the UI
         * thread so all player calls stay serialized. */
        QMetaObject::invokeMethod(this, "finishPrepare",
                                  Qt::QueuedConnection);
        break;
    case AIC_PLAYER_EVENT_DEMUXER_FORMAT_NOT_DETECTED:
        QMetaObject::invokeMethod(this, "failPrepare",
                                  Qt::QueuedConnection);
        break;
    case AIC_PLAYER_EVENT_PLAY_END:
        m_playing = false;
        emit stateChanged(false);
        emit finished();
        break;
    case AIC_PLAYER_EVENT_ERROR:
        m_playing = false;
        if (m_closing) {
            qWarning() << "[VideoService] component error during close, ignored:"
                       << data1;
            break;
        }
        qWarning() << "[VideoService] ERROR event data1=" << data1
                   << "position=" << m_position;
        emit error(QStringLiteral("播放错误 (%1)").arg(data1));
        break;
    default:
        break;
    }
}
