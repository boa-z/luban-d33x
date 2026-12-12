// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#include "capture_progress.h"
#include <errno.h>
#include <limits.h>
#include <poll.h>
#include <string.h>
#include <time.h>
#include <sys/ioctl.h>
#include <linux/videodev2.h>

static int now_ns(unsigned long long *out)
{
 struct timespec t;
 if (clock_gettime(CLOCK_MONOTONIC, &t) < 0) return -1;
 *out = (unsigned long long)t.tv_sec * 1000000000ULL + t.tv_nsec;
 return 0;
}
/* State 0 is an unused slot, never queue it. State 2 may still be owned by
 * a failed return: fail closed, do not steal it from an outstanding user. */
static int progress_check(struct capture_buffer_pool *p, unsigned timeout_ms)
{
 if (!p || p->fd < 0 || !p->count || p->count > CAPTURE_BUFFER_MAX ||
     !p->planes || p->planes > VIDEO_MAX_PLANES || !timeout_ms) {
  errno=EINVAL; return -1;
 }
 unsigned queued=0;
 for (unsigned i=0;i<p->count;i++) {
  unsigned state=atomic_load(&p->state[i]);
  if (state==1) {
   queued++;
  } else if (state!=0) {
   errno=EBUSY; return -1;
  }
 }
 if (!queued) { errno=EINVAL; return -1; }
 return 0;
}
/* Returns 0 to dequeue now, 1 to restart the loop, -1 to stop with *error set. */
static int progress_poll(int fd, unsigned long long deadline, unsigned long long *now, int *error)
{
 struct pollfd pfd={.fd=fd,.events=POLLIN};
 unsigned long long remaining=(deadline-*now+999999ULL)/1000000ULL;
 int rc=poll(&pfd,1,remaining>INT_MAX?INT_MAX:(int)remaining);
 int saved=errno;
 if (rc<0) {
  if (saved==EINTR) return 1;
  *error=saved; return -1;
 }
 if (pfd.revents&(POLLERR|POLLHUP|POLLNVAL)) { *error=EIO; return -1; }
 if (!rc || !(pfd.revents&POLLIN)) return 1;
 /* Readiness is not a completion. Recheck absolute deadline before DQ. */
 if (now_ns(now)<0) { *error=errno; return -1; }
 if (*now>=deadline) { *error=ETIMEDOUT; return -1; }
 return 0;
}
/* release rolls back ownership on failure, including EINTR. Returns 0 or an errno value. */
static int progress_requeue(struct capture_buffer_pool *p, unsigned index,
                            unsigned long long deadline, unsigned long long *now)
{
 for (;;) {
  if (capture_buffer_release(p,index)==0) return 0;
  int saved=errno;
  if (saved!=EINTR) return saved;
  if (now_ns(now)<0) return errno;
  if (*now>=deadline) return ETIMEDOUT;
 }
}
int capture_progress_wait(struct capture_buffer_pool *p, unsigned timeout_ms,
                          struct capture_progress_result *r)
{
 unsigned generation[CAPTURE_BUFFER_MAX] = {0};
 unsigned long long start, now, deadline;
 int error = 0, wait = 0;
 if (!r) { errno=EINVAL; return -1; }
 memset(r,0,sizeof(*r)); r->index=UINT_MAX;
 if (progress_check(p,timeout_ms)<0) return -1;
 if (now_ns(&start)<0) return -1;
 now=start; deadline=start+(unsigned long long)timeout_ms*1000000ULL;
 for (;;) {
  if (now_ns(&now)<0) { error=errno; break; }
  if (now>=deadline) { error=ETIMEDOUT; break; }
  if (wait) {
   int rc=progress_poll(p->fd,deadline,&now,&error);
   if (rc<0) break;
   if (rc>0) continue;
  }
  struct v4l2_plane planes[VIDEO_MAX_PLANES]={0};
  struct v4l2_buffer b={.type=V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE,
   .memory=V4L2_MEMORY_MMAP,.length=p->planes,.m.planes=planes};
  if (ioctl(p->fd,VIDIOC_DQBUF,&b)<0) {
   int saved=errno;
   if (saved==EINTR) continue;
   if (saved==EAGAIN) { wait=1; continue; }
   error=saved; break;
  }
  if (b.index>=p->count || atomic_load(&p->state[b.index])!=1) {
   error=EPROTO; break;
  }
  atomic_store(&p->state[b.index],2); r->dequeued++;
  unsigned completed=generation[b.index];
  error=progress_requeue(p,b.index,deadline,&now);
  if (error) break;
  generation[b.index]++; r->requeued++;
  if (completed) {
   r->index=b.index; r->generation=completed;
   break;
  }
  /* Drain no more than actual pool capacity before switching to poll. */
  if (r->dequeued>=p->count) wait=1;
 }
 if (now_ns(&now)<0 && !error) error=errno;
 r->elapsed_us=(now-start)/1000ULL;
 if (error) { errno=error; return -1; }
 return 0;
}
