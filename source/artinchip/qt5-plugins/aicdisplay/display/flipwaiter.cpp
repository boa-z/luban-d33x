/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#include "flipwaiter.h"

#include <errno.h>
#include <time.h>

FlipWaiter::FlipWaiter()
    : m_running(false)
    , m_pending(false)
    , m_done(true)
    , m_waitFn(nullptr)
    , m_waitArg(nullptr)
    , m_thread(0)
{
}

FlipWaiter::~FlipWaiter()
{
    stop();
}

bool FlipWaiter::start(void (*waitFn)(void *), void *arg)
{
    if (m_running)
        return true;

    m_waitFn = waitFn;
    m_waitArg = arg;
    m_pending = false;
    m_done = true;

    pthread_mutex_init(&m_lock, nullptr);
    pthread_cond_init(&m_reqCond, nullptr);
    pthread_cond_init(&m_doneCond, nullptr);

    m_running = true;
    if (pthread_create(&m_thread, nullptr, entry, this)) {
        m_running = false;
        pthread_cond_destroy(&m_doneCond);
        pthread_cond_destroy(&m_reqCond);
        pthread_mutex_destroy(&m_lock);
        return false;
    }
    return true;
}

void FlipWaiter::stop()
{
    if (!m_running)
        return;

    pthread_mutex_lock(&m_lock);
    m_running = false;
    pthread_cond_signal(&m_reqCond);
    pthread_mutex_unlock(&m_lock);

    // The thread may be inside waitFn(); the wait ends at the next
    // vsync (one frame period, set by the pixel clock), so the join
    // cannot block indefinitely.
    pthread_join(m_thread, nullptr);

    pthread_cond_destroy(&m_doneCond);
    pthread_cond_destroy(&m_reqCond);
    pthread_mutex_destroy(&m_lock);
}

void FlipWaiter::request()
{
    pthread_mutex_lock(&m_lock);
    m_done = false;
    m_pending = true;
    pthread_cond_signal(&m_reqCond);
    pthread_mutex_unlock(&m_lock);
}

bool FlipWaiter::waitDone(int timeoutMs)
{
    struct timespec ts;

    clock_gettime(CLOCK_REALTIME, &ts);
    // Split the delta so the multiplication cannot overflow int.
    ts.tv_sec += timeoutMs / 1000;
    ts.tv_nsec += (timeoutMs % 1000) * 1000000;
    // Normalize: the current tv_nsec is in [0, 10^9), so the sum can
    // exceed 10^9 and an unnormalized tv_nsec makes pthread_cond_
    // timedwait fail with EINVAL instead of waiting.
    if (ts.tv_nsec >= 1000000000) {
        ts.tv_sec += 1;
        ts.tv_nsec -= 1000000000;
    }

    bool done = true;
    pthread_mutex_lock(&m_lock);
    while (!m_done) {
        // Treat any error (ETIMEDOUT, and also EINVAL on a bad
        // timespec) as a bounded-wait exit rather than busy-spinning.
        if (pthread_cond_timedwait(&m_doneCond, &m_lock, &ts) != 0) {
            done = false;
            break;
        }
    }
    pthread_mutex_unlock(&m_lock);
    return done;
}

void *FlipWaiter::entry(void *arg)
{
    static_cast<FlipWaiter *>(arg)->run();
    return nullptr;
}

void FlipWaiter::run()
{
    pthread_mutex_lock(&m_lock);
    while (m_running) {
        while (!m_pending && m_running)
            pthread_cond_wait(&m_reqCond, &m_lock);
        if (!m_running)
            break;
        m_pending = false;
        pthread_mutex_unlock(&m_lock);

        m_waitFn(m_waitArg);

        pthread_mutex_lock(&m_lock);
        m_done = true;
        pthread_cond_broadcast(&m_doneCond);
    }
    pthread_mutex_unlock(&m_lock);
}
