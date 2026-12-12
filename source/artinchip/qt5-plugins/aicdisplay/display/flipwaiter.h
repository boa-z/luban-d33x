/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef FLIPWAITER_H
#define FLIPWAITER_H

#include <pthread.h>

/*
 * Asynchronous present synchronization helper shared by the fb, drm and
 * mpp_disp display backends.
 *
 * The renderer submits a frame (FBIOPAN_DISPLAY / atomic page flip) and
 * must not reuse the presented buffer until the presentation has taken
 * effect at the next vblank. The actual blocking wait runs on a
 * dedicated thread; the renderer only sleeps on a condition variable,
 * keeping the render of the next frame and the wait for the current
 * frame's vblank in parallel (same pattern as
 * lv_drivers/fbdev/lv_port_disp.c).
 *
 * waitFn() performs the backend-specific blocking wait (an ioctl or a
 * poll on the DRM fd) and is invoked on the waiter thread once per
 * request().
 */
class FlipWaiter
{
public:
    FlipWaiter();
    ~FlipWaiter();

    // Start the waiter thread. waitFn() is called with |arg| for each
    // pending request; it must return when the present took effect.
    bool start(void (*waitFn)(void *), void *arg);
    void stop();

    // Renderer side: arm the waiter after submitting a present.
    void request();

    // Renderer side: wait until the previous present took effect.
    // Returns true if signaled, false on timeout.
    //
    // Bounded on purpose. A present takes effect at the next vblank, i.e.
    // within one frame period, so a wait of several of them means the
    // display has stopped signalling altogether (vsync unsupported, pipe
    // off). Giving up keeps the UI thread alive and lets the frame go out
    // unsynchronized, which beats hanging. lv_port_disp.c, the reference
    // for this design, waits without a bound instead.
    static const int kWaitTimeoutMs = 100;   // ~6 vblanks at 60 Hz
    bool waitDone(int timeoutMs = kWaitTimeoutMs);

private:
    static void *entry(void *arg);
    void run();

    bool m_running;
    bool m_pending;             // guarded by m_lock
    bool m_done;                // guarded by m_lock
    void (*m_waitFn)(void *);
    void *m_waitArg;
    pthread_t m_thread;
    pthread_mutex_t m_lock;
    pthread_cond_t m_reqCond;   // renderer -> thread: wait requested
    pthread_cond_t m_doneCond;  // thread -> renderer: present took effect
};

#endif // FLIPWAITER_H
