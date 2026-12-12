// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#include "capture_buffer.h"
#include "capture_wait.h"
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include <errno.h>
int capture_buffer_init(struct capture_buffer_pool *p,int fd,unsigned count,unsigned planes) {
 if(!p||fd<0||!count||count>CAPTURE_BUFFER_MAX||!planes||planes>VIDEO_MAX_PLANES) {errno=EINVAL;return -1;}
 p->fd=fd;p->count=count;p->planes=planes;
 for(unsigned i=0;i<count;i++)atomic_init(&p->state[i],0);
 return 0;
}
int capture_buffer_release(struct capture_buffer_pool *p,unsigned index) {
 if(!p||index>=p->count) {errno=EINVAL;return -1;}
 struct v4l2_plane planes[VIDEO_MAX_PLANES]={0};
 struct v4l2_buffer b={.type=V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE,.memory=V4L2_MEMORY_MMAP,.index=index,.length=p->planes,.m.planes=planes};
 /* Atomically claim the return, including duplicate return from another thread.
  * Publish before QBUF can wake dequeue; never write state after success. */
 unsigned char previous=atomic_load(&p->state[index]);
 do {
  if(previous==1) {errno=EINVAL;return -1;}
 } while(!atomic_compare_exchange_weak(&p->state[index],&previous,1));
 if(ioctl(p->fd,VIDIOC_QBUF,&b)<0) {atomic_store(&p->state[index],previous);return -1;}
 return 0;
}
int capture_buffer_requeue_borrowed(struct capture_buffer_pool *p) {
 if(!p) {errno=EINVAL;return -1;}
 int rc=0;
 for(unsigned i=0;i<p->count;i++)
  if(atomic_load(&p->state[i])==2 && capture_buffer_release(p,i)<0)rc=-1;
 return rc;
}
int capture_buffer_acquire(struct capture_buffer_pool *p,struct capture_sample *s,int (*state)(void *),void *ctx) {
 if(!p||!s||!state) {errno=EINVAL;return -1;}
 struct v4l2_plane planes[VIDEO_MAX_PLANES]={0};
 struct v4l2_buffer b={.type=V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE,.memory=V4L2_MEMORY_MMAP,.length=p->planes,.m.planes=planes};
 int rc=capture_dequeue(p->fd,&b,state,ctx);if(rc)return rc;
 if(b.index>=p->count||atomic_load(&p->state[b.index])!=1) {errno=EPROTO;return -1;}
 atomic_store(&p->state[b.index],2);
 *s=(struct capture_sample){.index=b.index,.sequence=b.sequence,.timestamp=b.timestamp};return 0;
}
