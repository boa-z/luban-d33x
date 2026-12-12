// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#include "capture_device.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
void capture_device_init(struct capture_device *d)
{
 memset(d,0,sizeof(*d));d->fd=-1;
 for(unsigned i=0;i<CAPTURE_DEVICE_BUFFERS;i++)
  for(unsigned p=0;p<VIDEO_MAX_PLANES;p++)d->buffers[i][p].fd=-1;
}
int capture_device_open(struct capture_device *d,const char *path)
{
 if(!d||!path||d->fd>=0) {errno=EINVAL;return -1;}
 memset(&d->format,0,sizeof d->format);
 d->fd=open(path,O_RDWR|O_NONBLOCK|O_CLOEXEC);
 if(d->fd<0)return -1;
 struct v4l2_capability cap={0};
 if(ioctl(d->fd,VIDIOC_QUERYCAP,&cap)<0)goto fail;
 unsigned caps=cap.capabilities&V4L2_CAP_DEVICE_CAPS?cap.device_caps:cap.capabilities;
 if((caps&(V4L2_CAP_STREAMING|V4L2_CAP_VIDEO_CAPTURE_MPLANE))!=
    (V4L2_CAP_STREAMING|V4L2_CAP_VIDEO_CAPTURE_MPLANE)) {errno=ENOTSUP;goto fail;}
 return 0;
fail: {int saved=errno;close(d->fd);d->fd=-1;errno=saved;return -1;}
}
int capture_device_configure(struct capture_device *d,unsigned w,unsigned h,unsigned fmt,unsigned planes)
{
 if(!d||d->fd<0||d->allocated||!w||!h||!planes||planes>VIDEO_MAX_PLANES) {errno=EINVAL;return -1;}
 /* S_FMT may change the device even if readback fails. Never retain old metadata. */
 memset(&d->format,0,sizeof d->format);
 struct v4l2_format f={.type=V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE};
 f.fmt.pix_mp.width=w;f.fmt.pix_mp.height=h;f.fmt.pix_mp.pixelformat=fmt;f.fmt.pix_mp.num_planes=planes;
 if(ioctl(d->fd,VIDIOC_S_FMT,&f)<0)return -1;
 memset(&f,0,sizeof f);f.type=V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
 if(ioctl(d->fd,VIDIOC_G_FMT,&f)<0)return -1;
 if(!f.fmt.pix_mp.width||!f.fmt.pix_mp.height||!f.fmt.pix_mp.num_planes||f.fmt.pix_mp.num_planes>VIDEO_MAX_PLANES) {errno=EPROTO;return -1;}
 for(unsigned p=0;p<f.fmt.pix_mp.num_planes;p++)if(!f.fmt.pix_mp.plane_fmt[p].sizeimage) {errno=EPROTO;return -1;}
 d->format=f;return 0;
}
int capture_device_compact_nv16(const struct v4l2_format *f)
{
 if(!f) {errno=EINVAL;return -1;}
 const struct v4l2_pix_format_mplane *p=&f->fmt.pix_mp;
 if(f->type!=V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE||p->pixelformat!=V4L2_PIX_FMT_NV16||p->num_planes!=2||!p->width||!p->height||(p->width&1))goto invalid;
 for(unsigned i=0;i<2;i++)if(p->plane_fmt[i].bytesperline!=p->width||p->plane_fmt[i].sizeimage<(size_t)p->width*p->height)goto invalid;
 return 0;
invalid: errno=ENOTSUP;fprintf(stderr,"capture: inference requires compact two-plane NV16 (negotiated format/stride/sizeimage rejected)\n");return -1;
}
int capture_device_stop(struct capture_device *d)
{
 if(!d||!d->streaming)return 0;
 enum v4l2_buf_type t=V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
 if(ioctl(d->fd,VIDIOC_STREAMOFF,&t)<0)return -1;
 d->streaming=0;return 0;
}
int capture_device_release(struct capture_device *d)
{
 if(!d)return 0;
 if(capture_device_stop(d)<0)return -1;
 /* A partially dismantled pool is not restartable, even when cleanup retries. */
 d->count=0;
 int rc=0;
 for(unsigned i=0;i<CAPTURE_DEVICE_BUFFERS;i++)for(unsigned p=0;p<VIDEO_MAX_PLANES;p++) {
  struct capture_mapping *m=&d->buffers[i][p];
  /* Keep the complete mapping and allocation alive for a retry on failure. */
  if(m->address) {if(munmap(m->address,m->length)<0) {rc=-1;continue;}m->address=NULL;}
  if(m->fd>=0) {if(close(m->fd)<0)rc=-1;m->fd=-1;}m->length=0;
 }
 if(rc)return -1;
 if(d->allocated){struct v4l2_requestbuffers r={.type=V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE,.memory=V4L2_MEMORY_MMAP};if(ioctl(d->fd,VIDIOC_REQBUFS,&r)<0)rc=-1;else d->allocated=0;}
 d->count=0;return rc;
}
int capture_device_allocate(struct capture_device *d,unsigned count)
{
 if(!d||d->fd<0||d->allocated||!count||count>CAPTURE_DEVICE_BUFFERS||!d->format.fmt.pix_mp.num_planes) {errno=EINVAL;return -1;}
 struct v4l2_requestbuffers req={.count=count,.type=V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE,.memory=V4L2_MEMORY_MMAP};
 if(ioctl(d->fd,VIDIOC_REQBUFS,&req)<0)return -1;
 d->allocated=1;
 if(req.count<count) {errno=ENOMEM;goto fail;}
 d->count=count;
 for(unsigned i=0;i<count;i++) {
  struct v4l2_plane planes[VIDEO_MAX_PLANES]={0};
  struct v4l2_buffer b={.type=req.type,.memory=V4L2_MEMORY_MMAP,.index=i,.length=d->format.fmt.pix_mp.num_planes,.m.planes=planes};
  if(ioctl(d->fd,VIDIOC_QUERYBUF,&b)<0)goto fail;
  if(b.length!=d->format.fmt.pix_mp.num_planes) {errno=EPROTO;goto fail;}
  for(unsigned p=0;p<b.length;p++) {
   if(planes[p].length<d->format.fmt.pix_mp.plane_fmt[p].sizeimage) {errno=EPROTO;goto fail;}
   struct v4l2_exportbuffer e={.type=req.type,.index=i,.plane=p,.flags=O_CLOEXEC};
   if(ioctl(d->fd,VIDIOC_EXPBUF,&e)<0)goto fail;
   struct capture_mapping *m=&d->buffers[i][p];m->fd=e.fd;m->length=planes[p].length;
   void *address=mmap(NULL,m->length,PROT_READ|PROT_WRITE,MAP_SHARED,d->fd,planes[p].m.mem_offset);
   if(address==MAP_FAILED)goto fail;
   m->address=address;
  }
 }
 return 0;
fail: {int saved=errno;capture_device_release(d);errno=saved;return -1;}
}
int capture_device_start(struct capture_device *d)
{
 if(!d||!d->allocated||!d->count) {errno=EINVAL;return -1;}
 if(d->streaming)return 0;
 enum v4l2_buf_type t=V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
 if(ioctl(d->fd,VIDIOC_STREAMON,&t)<0)return -1;
 d->streaming=1;return 0;
}
int capture_device_close(struct capture_device *d)
{
 if(!d)return 0;
 /* A failed STREAMOFF must not authorize unmapping possibly live DMA. */
 int rc=capture_device_release(d);if(rc)return -1;
 if(d->fd>=0) {if(close(d->fd)<0)rc=-1;d->fd=-1;d->allocated=0;}
 return rc;
}
