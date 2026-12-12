// SPDX-License-Identifier: Apache-2.0
/*
 * Copyright (C) 2025-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#include <linux/dma-buf.h>
#include <linux/dma-heap.h>
#include <linux/videodev2.h>
#include <linux/v4l2-subdev.h>
#include <linux/fb.h>
#include <sys/time.h>
#include <pthread.h>
#include <time.h>

#include <drm/drm_fourcc.h>

#include <video/artinchip_fb.h>
#include <artinchip/sample_base.h>

#include "mediactl.h"
#include "v4l2subdev.h"

#include "vin_dev.h"

struct vin_render_info g_render_info[VIN_DEV_NUM_MAX] = {0};
/* Render-thread-owned claims and current scanout. Producer can replace only
 * ready (unclaimed) publication under info->mutex, never these snapshots. */
static struct { int valid, queue; unsigned index; } claimed[VIN_DEV_NUM_MAX], active[VIN_DEV_NUM_MAX];
/* Written only by the renderer, returned through pthread_join. Capture workers
 * own g_vdata[].result; writing it here races their final result publication. */
static int render_result;
/* Separate from info->cond (producer acknowledgement only). Lock order is
 * wake_mutex -> info->mutex. Publishers MUST release info->mutex before
 * notifying, so a publication between the predicate check and wait cannot
 * lose its wakeup or invert the lock order. Never call notify from a signal
 * handler; the monotonic timeout below observes signal-driven g_running. */
static pthread_mutex_t render_wake_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t render_wake_cond;
static int render_wake_error;

void drm_render_notify(void)
{
    if (render_wake_error)
        return;
    pthread_mutex_lock(&render_wake_mutex);
    pthread_cond_signal(&render_wake_cond);
    pthread_mutex_unlock(&render_wake_mutex);
}

static int render_pending(void)
{
 int pending=0;
 for(unsigned i=0;i<g_vin_dev_num;i++) {
  pthread_mutex_lock(&g_render_info[i].mutex);
  pending |= g_render_info[i].ready;
  pthread_mutex_unlock(&g_render_info[i].mutex);
 }
 return pending;
}
/* Returns pending work, stopped, or a wait failure. Timeout is solely a
 * bounded stop check; frame publication wakes immediately, independent of
 * refresh rate. Spurious wakeups recheck the predicate without collecting. */
static int render_wait_pending(void)
{
    int pending, rc = 0;
    pthread_mutex_lock(&render_wake_mutex);
    while (!(pending = render_pending()) && g_running) {
        struct timespec until;
        clock_gettime(CLOCK_MONOTONIC, &until);
        until.tv_nsec += 100000000L;
        if (until.tv_nsec >= 1000000000L) {
            until.tv_nsec -= 1000000000L;
            until.tv_sec++;
        }
        rc = pthread_cond_timedwait(&render_wake_cond, &render_wake_mutex, &until);
        if (rc && rc != ETIMEDOUT) {
            pthread_mutex_unlock(&render_wake_mutex);
            return -1;
        }
    }
    pthread_mutex_unlock(&render_wake_mutex);
    return pending;
}

static void complete_render_req(int failed)
{
 for(unsigned i=0;i<g_vin_dev_num;i++)if(claimed[i].valid) {
  if(!failed) {
   if(active[i].valid && active[i].queue && vin_queue_buf(active[i].index,i)<0) {render_result=-1;g_running=false;}
   active[i]=claimed[i];
  }
  claimed[i].valid=0;
 }
}


static uint64_t render_now_ns(void)
{
	struct timespec value;

	clock_gettime(CLOCK_MONOTONIC, &value);
	return (uint64_t)value.tv_sec * 1000000000ULL + (uint64_t)value.tv_nsec;
}

static double render_elapsed_ms(uint64_t start, uint64_t end)
{
	return (double)(end - start) / 1000000.0;
}

u32 mode_get_fps(drmModeModeInfo *mode)
{
	u32 num, den;

	num = mode->clock;
	den = mode->htotal * mode->vtotal;

	if (mode->flags & DRM_MODE_FLAG_INTERLACE)
		num *= 2;
	if (mode->flags & DRM_MODE_FLAG_DBLSCAN)
		den *= 2;
	if (mode->vscan > 1)
		den *= mode->vscan;

	return num * 1000.00 / den;
}

int fb_set_prop_id(drmModeAtomicReq *req, u32 plane_id, u32 prop_id, u32 value, int dev_id)
{
	if (drmModeAtomicAddProperty(req, plane_id, prop_id, value) < 0) {
		ERR("Dev%d: Failed to add property %d: %d, return %d[%s]\n",
			dev_id, prop_id, value, errno, strerror(errno));
		return -1;
	}

	return 0;
}

int collect_render_req(drmModeAtomicReq *req, int dev_id)
{
	struct vin_render_info *info = &g_render_info[dev_id];
	u32 prop_val[VIN_PROP_NUM_MAX] = {0};
	u32 prop_id[VIN_PROP_NUM_MAX] = {0};
	u32 i, valid = 0, plane_id = 0;

	pthread_mutex_lock(&info->mutex);
	if (info->ready && info->plane_id) {
		memcpy(prop_val, info->prop_val, sizeof(u32) * VIN_PROP_NUM_MAX);
		memcpy(prop_id, info->prop_id, sizeof(u32) * VIN_PROP_NUM_MAX);
		claimed[dev_id].valid=1;
        claimed[dev_id].index=info->buf_index;
        claimed[dev_id].queue=info->queue;
		plane_id = info->plane_id;

		valid = 1;
		info->ready = false;
		info->recv_cnt++;
	}
	pthread_mutex_unlock(&info->mutex);
	if (valid) {
		pthread_cond_signal(&info->cond);

		for (i = 0; i < VIN_PROP_NUM_MAX; i++) {
			if (!prop_id[i])
				continue;

			if (fb_set_prop_id(req, plane_id, prop_id[i], prop_val[i], dev_id)<0)
                return -1;
		}
	}

	return valid;
}

void show_render_stats(void)
{
	struct vin_render_info *info = g_render_info;

	for (int i = 0; (u32)i < g_vin_dev_num; i++, info++) {
		printf("Dev%d render: %d/%d, drop %d, delay %d\n", i,
				info->recv_cnt, info->send_cnt,
				info->drop_cnt, info->delay_cnt);
	}
}

void *drm_render_thread(void *arg)
{
	struct aic_fb_info *fb_info = &g_mdev.fb_info;
	drmModeAtomicReq *req = NULL;
	int i, ret = 0, req_cnt = 0;
	u32 cnt = 0;
	uint64_t collect_count = 0, commit_count = 0;
	double collect_sum_ms = 0.0, collect_max_ms = 0.0;
	double commit_sum_ms = 0.0, commit_max_ms = 0.0;

	(void)arg;

	ret = mode_get_fps(fb_info->mode);
	printf("Current DRM FPS: %d\n\n", ret);
	if (render_wake_error)
        goto failed;

	while ((ret = render_wait_pending()) > 0) {
		if (!req) {
			req = drmModeAtomicAlloc();
			if (!req) {
				ERR("Failed to alloc atomic request\n");
				goto failed;
			}
		}

		req_cnt = 0;
                {
			uint64_t begin = render_now_ns();

			for (i = 0; (u32)i < g_vin_dev_num; i++) {
                int collected=collect_render_req(req,i);
                if(collected<0)goto failed;
                req_cnt+=collected;
            }
			if (req_cnt) {
				double milliseconds = render_elapsed_ms(begin, render_now_ns());

				collect_count++;
				collect_sum_ms += milliseconds;
				if (milliseconds > collect_max_ms)
					collect_max_ms = milliseconds;
			}
		}

		if (g_verbose && req_cnt)
			DBG("Will commit %d planes\n", req_cnt);

		if (req_cnt) {
            if(g_mdev.fb_fd<0)goto failed;
			uint64_t begin = render_now_ns();

			ret = drmModeAtomicCommit(g_mdev.fb_fd, req, 0, NULL);
            complete_render_req(ret);
                        {
				double milliseconds = render_elapsed_ms(begin, render_now_ns());

				commit_count++;
				commit_sum_ms += milliseconds;
				if (milliseconds > commit_max_ms)
					commit_max_ms = milliseconds;
			}

			if (ret) {
				ERR("Atomic commit %d plane failed. Err %d[%s]\n",
					req_cnt, errno, strerror(errno));
                goto failed;
			}
			drmModeAtomicFree(req);
			req = NULL;
			cnt++;
		}

	}
	if (ret < 0)
		goto failed;
	printf("DRM render total %d frames\n\n", cnt);
	printf("[RENDER_TIMING] stage=collect_props count=%llu avg_ms=%.3f max_ms=%.3f\n",
		(unsigned long long)collect_count,
		collect_count ? collect_sum_ms / (double)collect_count : 0.0,
		collect_max_ms);
	printf("[RENDER_TIMING] stage=atomic_commit count=%llu avg_ms=%.3f max_ms=%.3f\n",
		(unsigned long long)commit_count,
		commit_count ? commit_sum_ms / (double)commit_count : 0.0,
		commit_max_ms);

err:
	if (req)
		drmModeAtomicFree(req);

	show_render_stats();
	g_running = false;
	return (void *)(intptr_t)render_result;
failed:
    complete_render_req(-1);
    render_result=-1;
    goto err;
}

void drm_render_init(void)
{
	if (g_running)
		return;

	render_result=0;
    pthread_condattr_t attr;
    render_wake_error = pthread_condattr_init(&attr);
    if (!render_wake_error) {
        render_wake_error = pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
        if (!render_wake_error)
            render_wake_error = pthread_cond_init(&render_wake_cond, &attr);
        pthread_condattr_destroy(&attr);
    }
	memset(claimed,0,sizeof claimed);memset(active,0,sizeof active);
	for (int i = 0; i < VIN_DEV_NUM_MAX; i++) {
		pthread_mutex_init(&g_render_info[i].mutex, NULL);
		pthread_cond_init(&g_render_info[i].cond, NULL);
	}
}

int drm_render_deinit(void)
{
 if (g_running) return -1;
 /* Blocking plane disable is required before freeing framebuffer mappings.
  * Host tests validate the call ordering, not the hardware completion semantics. */
 int rc=0;
 for(unsigned i=0;i<g_vin_dev_num;i++)if(g_mdev.fb_info.plane_id[i]) {
  if(drmModeSetPlane(g_mdev.fb_fd,g_mdev.fb_info.plane_id[i],0,0,0,0,0,0,0,0,0,0,0)<0)rc=-1;
 }
 if(rc)return -1;
 if(!render_wake_error)pthread_cond_destroy(&render_wake_cond);

	for (int i = 0; i < VIN_DEV_NUM_MAX; i++) {
		pthread_mutex_destroy(&g_render_info[i].mutex);
		pthread_cond_destroy(&g_render_info[i].cond);
	}
 return 0;
}
