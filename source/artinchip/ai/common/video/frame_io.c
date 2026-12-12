// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#include "frame_io.h"
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
static int bad(int e) { errno=e; return -1; }
static int geometry(size_t w,size_t h,size_t *bytes) {
 if (!w || (w&1) || !h) return bad(EINVAL);
 if (w>SIZE_MAX/h || w*h>SIZE_MAX/2) return bad(EOVERFLOW);
 *bytes=w*h*2; return 0;
}
int vt_nv16_validate(const struct vt_nv16 *f) {
 size_t n;
 if (!f) return bad(EINVAL);
 if (geometry(f->width,f->height,&n)) return -1;
 for(int i=0;i<2;i++) {
  const struct vt_plane *p=&f->plane[i];
  if (!p->data || p->stride<f->width) return bad(EINVAL);
  if (f->height-1>(SIZE_MAX-f->width)/p->stride) return bad(EOVERFLOW);
  if(p->capacity<(f->height-1)*p->stride+f->width) return bad(ENOBUFS);
 }
 return 0;
}
static int transfer(int fd,void *data,size_t n,int writing) {
 unsigned char *p=data;
 while(n) {
  size_t part=n>1048576?1048576:n;
  ssize_t k=writing?write(fd,p,part):read(fd,p,part);
  if(k<0 && errno==EINTR) continue;
  if(k<0) return -1;
  if(!k) return bad(EIO);
  p+=k; n-=(size_t)k;
 }
 return 0;
}
static int frame_io(int fd,const struct vt_nv16 *f,int writing) {
 if(vt_nv16_validate(f)) return -1;
 for(int i=0;i<2;i++) {
  if(f->plane[i].stride==f->width) {
   if(transfer(fd,f->plane[i].data,f->width*f->height,writing)) return -1;
  } else {
   for(size_t y=0;y<f->height;y++)
    if(transfer(fd,(char*)f->plane[i].data+y*f->plane[i].stride,f->width,writing)) return -1;
  }
 }
 return 0;
}
int vt_source_open(struct vt_source *s,const char *path,size_t w,size_t h,int loop) {
 size_t n; struct stat st;
 if(!s || s->fd>=0) return bad(EINVAL);
 if(!path) return 0;
 if(geometry(w,h,&n)) return -1;
 int fd=open(path,O_RDONLY|O_NONBLOCK);
 if(fd<0) return -1;
 if(fstat(fd,&st)<0) { int e=errno; close(fd); return bad(e); }
 if(!S_ISREG(st.st_mode) || st.st_size<=0 || (uint64_t)st.st_size%n) { close(fd); return bad(EINVAL); }
 *s=(struct vt_source){.fd=fd,.loop=!!loop,.width=w,.height=h,.frames=(uint64_t)st.st_size/n}; return 0;
}
int vt_source_read(struct vt_source *s,const struct vt_nv16 *f,struct vt_replay *id) {
 if(id) *id=(struct vt_replay){0};
 if(!s) return bad(EINVAL);
 if(s->fd<0) return 0;
 if(s->failed) return bad(EIO);
 if(!f || f->width!=s->width || f->height!=s->height || vt_nv16_validate(f)) return bad(EINVAL);
 if(s->next==s->frames) {
  if(!s->loop) return 0;
  if(s->epoch==UINT64_MAX) return bad(EOVERFLOW);
  if(lseek(s->fd,0,SEEK_SET)<0) { s->failed=1; return -1; }
  s->next=0; ++s->epoch;
 }
 if(frame_io(s->fd,f,0)) { s->failed=1; return -1; }
 if(id) *id=(struct vt_replay){s->next,s->epoch,1};
 ++s->next; return 1;
}
int vt_source_close(struct vt_source *s) {
 if(!s) return bad(EINVAL);
 int fd=s->fd; s->fd=-1; return fd<0?0:close(fd);
}
int vt_sink_open(struct vt_sink *s,const char *path,const struct vt_source *src) {
 return vt_sink_open_guarded(s,path,src,NULL);
}
int vt_sink_open_guarded(struct vt_sink *s,const char *path,const struct vt_source *src,const struct vt_sink *peer) {
 struct stat a,b;
 if(!s || s->fd>=0) return bad(EINVAL);
 if(!path) return 0;
 int fd=open(path,O_CREAT|O_WRONLY|O_NONBLOCK,0644);
 if(fd<0) return -1;
 if(fstat(fd,&a)<0) goto fail;
 if(!S_ISREG(a.st_mode)) { errno=EINVAL; goto fail; }
 if(src && src->fd>=0) {
  if(fstat(src->fd,&b)<0) goto fail;
  if(a.st_dev==b.st_dev && a.st_ino==b.st_ino) { errno=EINVAL; goto fail; }
 }
 if(peer && peer->fd>=0) {
  if(fstat(peer->fd,&b)<0) goto fail;
  if(a.st_dev==b.st_dev && a.st_ino==b.st_ino) { errno=EINVAL; goto fail; }
 }
 if(ftruncate(fd,0)<0) goto fail;
 *s=(struct vt_sink){.fd=fd}; return 0;
fail: { int e=errno; close(fd); return bad(e); }
}
int vt_sink_write(struct vt_sink *s,const struct vt_nv16 *f) {
 if(!s) return bad(EINVAL);
 if(s->fd<0) return 0;
 if(s->failed) return bad(EIO);
 if(frame_io(s->fd,f,1)) { s->failed=1; return -1; } return 0;
}
int vt_sink_metadata(struct vt_sink *s,const struct vt_metadata *m) {
 char b[768];
 if(!s) return bad(EINVAL);
 if(s->fd<0) return 0;
 if(!m) return bad(EINVAL);
 if(s->failed) return bad(EIO);
 int n=snprintf(b,sizeof b,"{\"schema\":1,\"index_domain\":\"application\",\"clock\":\"CLOCK_MONOTONIC\",\"display_valid\":%d,\"display_capture_index\":%"PRIu64",\"result_valid\":%d,\"result_source_index\":%"PRIu64",\"stamp_valid\":%d,\"source_stamp_ns\":%"PRIu64",\"age_valid\":%d,\"age_ns\":%"PRIu64",\"replay_valid\":%d,\"source_frame\":%"PRIu64",\"loop_epoch\":%"PRIu64"}\n",!!m->display_valid,m->display_capture_index,!!m->result_valid,m->result_source_index,!!m->stamp_valid,m->source_stamp_ns,!!m->age_valid,m->age_ns,!!m->replay.valid,m->replay.source_frame,m->replay.loop_epoch);
 if(n<0 || (size_t)n>=sizeof b) return bad(EOVERFLOW);
 if(transfer(s->fd,b,(size_t)n,1)) { s->failed=1; return -1; } return 0;
}
int vt_sink_close(struct vt_sink *s) {
 if(!s) return bad(EINVAL);
 int fd=s->fd, failed=s->failed; s->fd=-1; s->failed=0;
 if(fd>=0 && close(fd)<0) return -1;
 return failed?bad(EIO):0;
}
