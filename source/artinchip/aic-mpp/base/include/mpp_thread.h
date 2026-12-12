/*
 * Copyright (c) 2022-2026, ArtInChip Technology Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Author: <che.jiang@artinchip.com>
 * Desc: mpp thread interface
 */

#ifndef MPP_THREAD_H
#define MPP_THREAD_H

#include <stdint.h>
#include <inttypes.h>
#include <string.h>
#include <unistd.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MPP_WAIT_FOREVER  (-1)

typedef void *mpp_sem_t;
typedef void *mpp_thread_t;
typedef void (*mpp_thread_entry_t)(void *argument);

/* Semaphore */
mpp_sem_t mpp_sem_create(void);
void mpp_sem_delete(mpp_sem_t sem);
int mpp_sem_signal(mpp_sem_t sem);
int mpp_sem_wait(mpp_sem_t sem, int64_t us);

/* Thread */
mpp_thread_t mpp_thread_create(const char *name, uint32_t stack_size, uint32_t prio,
                               mpp_thread_entry_t entry, void *args);
void mpp_thread_delete(mpp_thread_t thread);
int mpp_thread_suspend(mpp_thread_t thread);
int mpp_thread_resume(mpp_thread_t thread);

/*
 * Thread I/O priority, mapped onto the kernel's ioprio classes.  What these do
 * depends on the I/O scheduler: mq-deadline and BFQ honour the class, only BFQ
 * honours the level as well, and kyber/none ignore ioprio entirely.
 */
enum mpp_io_prio {
	MPP_IO_PRIO_IDLE = 0,		/* yield to everything, may be starved */
	MPP_IO_PRIO_BE = 1,		/* best-effort, lowest level */
	MPP_IO_PRIO_DEFAULT = 2,	/* drop the override */
};

/* Linux only; a no-op on RTOS. */
int mpp_thread_set_io_prio(enum mpp_io_prio prio);

#ifdef __cplusplus
}
#endif

#endif /* MPP_THREAD_H */
