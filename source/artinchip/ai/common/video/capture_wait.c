// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#include "capture_wait.h"
#include <errno.h>
#include <poll.h>
#include <time.h>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
int capture_dequeue(int fd,struct v4l2_buffer *buf,int (*state)(void *),void *ctx) {
 int retry=0;
 for(;;) {
  int s=state(ctx);if(s<=0)return s<0?-1:1;
  /* Persistent spurious readiness/EAGAIN must not spin. This is only a
   * retry backoff; the normal ready path incurs no additional delay. */
  if(retry) {(void)poll(NULL,0,1);retry=0;}
  struct pollfd p={.fd=fd,.events=POLLIN|POLLRDNORM};
  int rc=poll(&p,1,50);
  if(rc<0) {if(errno==EINTR)continue;return -1;}
  s=state(ctx);if(s<=0)return s<0?-1:1;
  if(!rc)continue;
  if(p.revents&POLLNVAL) {errno=EBADF;return -1;}
  /* A driver may return readable together with ERR/HUP: try to drain the
   * queued capture buffer first. POLLOUT is not capture readiness. */
  if(p.revents&(POLLIN|POLLRDNORM)) {
   if(!ioctl(fd,VIDIOC_DQBUF,buf))return 0;
   if(errno!=EAGAIN&&errno!=EINTR)return -1;
   retry=1;
  }
  if(p.revents&(POLLERR|POLLHUP)) {errno=EIO;return -1;}
 }
}
