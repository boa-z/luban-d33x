/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef DRMBACKEND_H
#define DRMBACKEND_H

#include <QSize>
#include <QImage>
#include <QVector>
#include <QAtomicInt>
#include <xf86drm.h>
#include <xf86drmMode.h>

#include "../displaybackend.h"
#include "../flipwaiter.h"

struct DrmBuffer {
    DrmBuffer() : handle(0), pitch(0), size(0), fbId(0), map(nullptr),
        dmaFd(-1) {}
    uint32_t handle;
    uint32_t pitch;
    uint64_t size;
    uint32_t fbId;
    void *map;
    int dmaFd;   // cached dmabuf fd, exported lazily by bufferDmaFd()
};

struct DrmOutput {
    DrmOutput() : savedCrtc(nullptr), backBuf(0), planeId(0), blobId(0),
        flipDone(0), req(nullptr), propFbId(0), propCrtcId(0), propSrcX(0),
        propSrcY(0), propSrcW(0), propSrcH(0), propCrtcX(0), propCrtcY(0),
        propCrtcW(0), propCrtcH(0), propModeId(0), propActive(0),
        propConnCrtcId(0) {}
    uint32_t connId;
    uint32_t encId;
    uint32_t crtcId;
    uint32_t crtcIdx;
    drmModeModeInfo mode;
    drmModeCrtc *savedCrtc;
    DrmBuffer bufs[2];
    int backBuf;

    // Atomic API state
    uint32_t planeId;
    uint32_t blobId;
    // Written by the renderer before commit and by the page flip
    // handler on the FlipWaiter thread.
    QAtomicInt flipDone;
    drmModeAtomicReq *req;
    // Cached property IDs for atomic commits
    uint32_t propFbId, propCrtcId, propSrcX, propSrcY, propSrcW, propSrcH;
    uint32_t propCrtcX, propCrtcY, propCrtcW, propCrtcH;
    uint32_t propModeId, propActive, propConnCrtcId;

    QSize size() const { return QSize(mode.hdisplay, mode.vdisplay); }
};

class DrmBackend : public DisplayBackend
{
public:
    DrmBackend();
    ~DrmBackend();

    bool open(const QString &path = QStringLiteral("/dev/dri/card0"));
    void close();

    int outputCount() const { return m_outputs.count(); }
    DrmOutput *output(int idx) { return &m_outputs[idx]; }

    bool setMode(int outputIdx);
    void restoreMode(int outputIdx);
    void swapBuffers(int outputIdx);

    int fd() const { return m_fd; }
    int exportDmaBuf(uint32_t handle) const;
    int bufferMode() const { return m_bufferMode; }

    // DisplayBackend interface
    bool init() override;
    void cleanup() override;
    int screenCount() const override { return outputCount(); }
    QSize screenSize(int idx) const override { return m_outputs[idx].size(); }
    QImage::Format screenFormat(int idx) const override;
    int screenDepth(int idx) const override;
    QSizeF screenPhysicalSize(int idx) const override;
    void *bufferMap(int idx) override;
    uint32_t bufferPitch(int idx) const override;
    QSize bufferSize(int idx) const override { return m_outputs[idx].size(); }
    int bufferDmaFd(int idx) const override;
    uint32_t bufferPhyAddr(int idx) const override { Q_UNUSED(idx) return 0; }
    int bufferCount(int idx) const override
    { Q_UNUSED(idx) return m_bufferMode == 1 ? 1 : 2; }
    void swap(int idx) override { swapBuffers(idx); }
    void waitBackBufferReady(int idx) override;

    static uint32_t defaultDrmFormat();
    static QImage::Format imageFormatForDrm(uint32_t drmFormat);
    static int depthForDrmFormat(uint32_t drmFormat);

private:
    bool findConnector(DrmOutput *output);
    bool findPlane(DrmOutput *output);
    bool createFramebuffers(DrmOutput *output);
    bool createOneBuffer(DrmOutput *output, int idx, const QSize &size);
    void destroyBuffers(DrmOutput *output);
    void destroyDumbBuffer(uint32_t handle);
    bool atomicCommit(DrmOutput *output, uint32_t fbId, bool modeset);
    // FlipWaiter callback: consume DRM events until the page flip
    // event arrives (single-output assumption, output 0).
    static void flipWait(void *arg);

    static void pageFlipHandler(int fd, unsigned int sequence,
                                unsigned int tv_sec, unsigned int tv_usec,
                                void *user_data);

    int m_fd;
    int m_bufferMode;
    QVector<DrmOutput> m_outputs;
    FlipWaiter m_flipWaiter;
};

#endif // DRMBACKEND_H
