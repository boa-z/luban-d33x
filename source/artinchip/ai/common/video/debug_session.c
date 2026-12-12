// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#include "debug_session.h"
#include "video_plane.h"
#include "ai_debug.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <linux/dma-buf.h>
static const char *env(const char *n) {const char *p=ai_debug_env(n);return p&&*p?p:NULL;}
const char *vt_review_path(const char *legacy,const char *fallback) {
 const char *p=env(legacy);if(!p)p=env(fallback);return p?p:env("AI_DEBUG_REVIEW_NV16");
}
static int paths(const struct vt_session_config *c) {
 const char *p[]={c->source,c->capture,c->review,c->metadata};
 struct stat st[4];int exists[4]={0};
 for(int i=0;i<4;i++)if(p[i]) {
  if(!stat(p[i],st+i)) {if(!S_ISREG(st[i].st_mode)) {errno=EINVAL;return -1;}exists[i]=1;}
  else if(errno!=ENOENT)return -1;
  for(int j=0;j<i;j++)if(p[j]&&(!strcmp(p[i],p[j])||(exists[i]&&exists[j]&&st[i].st_dev==st[j].st_dev&&st[i].st_ino==st[j].st_ino))) {errno=EINVAL;return -1;}
 }
 if(p[3]&&!p[2]) {errno=EINVAL;return -1;}
 return 0;
}
int vt_session_config_env(struct vt_session_config *c,const char *legacy,const char *fallback) {
 *c=(struct vt_session_config){.source=env("AI_DEBUG_REPLAY_NV16"),.capture=env("AI_DEBUG_CAPTURE_NV16"),.review=vt_review_path(legacy,fallback),.metadata=env("AI_DEBUG_REVIEW_METADATA")};
 const char *loop=env("AI_DEBUG_REPLAY_LOOP");
 if(loop&&strcmp(loop,"0")&&strcmp(loop,"1")&&(c->source||c->capture||c->review||c->metadata)) {errno=EINVAL;return -1;}
 c->loop=loop&&!strcmp(loop,"1");return 0;
}
int vt_session_preflight(int argc,char **argv,const char *legacy,const char *fallback) {
 struct vt_session_config c;if(vt_session_config_env(&c,legacy,fallback))return -1;
 return vt_session_preflight_config(argc,argv,&c);
}
int vt_session_preflight_config(int argc,char **argv,const struct vt_session_config *c) {
 int enabled=c->review||c->capture||c->source||c->metadata;
 if(!enabled)return 0;
 /* Reject -o before video_app's truncating open; also bound test use to VIN0.
  * Only p/l/u/v are no-argument short switches in the established CLI. */
 for(int i=1;i<argc;i++) {
  const char *p=argv[i];if(p[0]!='-')continue;
  if(p[1]=='-') {
   size_t n=strcspn(p+2,"=");
   if(n&&((n<=7&&!strncmp(p+2,"outfile",n))||(n<=7&&!strncmp(p+2,"dev_num",n)))) {errno=EINVAL;return -1;}
   int noarg=n&&((n<=5&&!strncmp(p+2,"print",n))||(n<=4&&!strncmp(p+2,"list",n))||(n<=5&&!strncmp(p+2,"usage",n)));
   if(!strchr(p,'=')&&!noarg)i++;
  } else for(p++;*p;p++) {
   if(*p=='o'||*p=='n') {errno=EINVAL;return -1;}
   if(!strchr("pluv",*p)) {if(!p[1])i++;break;}
  }
 }
 if(c->loop!=0&&c->loop!=1) {errno=EINVAL;return -1;}
 return paths(c);
}
int vt_session_begin(const struct video_capture_info *i,void **out,const char *legacy,const char *fallback) {
 struct vt_session_config c;*out=NULL;if(vt_session_config_env(&c,legacy,fallback))return -1;
 return vt_session_begin_config(i,out,&c);
}
int vt_session_begin_config(const struct video_capture_info *i,void **out,const struct vt_session_config *c) {
 *out=NULL;
 const char *review=c->review,*src=c->source,*cap=c->capture,*meta=c->metadata;
 if(!review&&!src&&!cap&&!meta)return 0;
 if(i->dev_id||i->out_to_file||i->width!=1280||i->height!=720) {errno=EINVAL;return -1;}
 if(vt_session_preflight_config(0,NULL,c))return -1;
 struct vt_session *s=calloc(1,sizeof *s);if(!s)return -1;
 s->source=(struct vt_source)VT_SOURCE_INIT;s->capture=(struct vt_sink)VT_SINK_INIT;
 s->config=*c;s->width=i->width;s->height=i->height;s->review=review;s->metadata=meta;*out=s;
 if(vt_source_open(&s->source,src,i->width,i->height,c->loop)||vt_sink_open(&s->capture,cap,&s->source)) {s->failed=1;return -1;}
 return 0;
}
int vt_session_end(void *state) {
 struct vt_session *s=state;if(!s)return 0;int rc=s->failed?-1:0;
 if(vt_sink_close(&s->capture))rc=-1;
 if(vt_source_close(&s->source))rc=-1;
 free(s);return rc;
}
static struct vt_nv16 frame(struct video_plane *p,int w,int h) {
 return (struct vt_nv16){w,h,{{p[0].vaddr,w,p[0].len},{p[1].vaddr,w,p[1].len}}};
}
static int sync_plane(struct video_plane *p,uint64_t flags){struct dma_buf_sync d={.flags=flags};return ioctl(p->fd,DMA_BUF_IOCTL_SYNC,&d);}
int vt_session_input(struct vt_session *s,struct video_plane *p) {
 if(!s|| (s->source.fd<0&&s->capture.fd<0))return 0;
 if(s->failed||!p) {errno=EINVAL;return -1;}
 struct vt_nv16 f=frame(p,s->width,s->height);int ys=0,us=0,rc=-1;
 if(vt_nv16_validate(&f))goto done;
 if(sync_plane(p,DMA_BUF_SYNC_START|DMA_BUF_SYNC_RW))goto done;
 ys=1;
 if(sync_plane(p+1,DMA_BUF_SYNC_START|DMA_BUF_SYNC_RW))goto done;
 us=1;
 if(s->source.fd>=0) {int n=vt_source_read(&s->source,&f,&s->replay);if(n!=1) {if(!n) {errno=ENODATA;fprintf(stderr,"[AI_DEBUG_REPLAY] EOF; stopping, not a camera fallback\n");}goto done;}}
 if(vt_sink_write(&s->capture,&f))goto done;
 rc=0;
 done:
 if(us&&sync_plane(p+1,DMA_BUF_SYNC_END|DMA_BUF_SYNC_RW))rc=-1;
 if(ys&&sync_plane(p,DMA_BUF_SYNC_END|DMA_BUF_SYNC_RW))rc=-1;
 if(rc)s->failed=1;
 return rc;
}
int vt_session_review(struct vt_session *s,const char *path,struct video_plane *p,int w,int h,uint32_t display,uint32_t result,uint64_t stamp,uint64_t now,int valid) {
 if(s) {path=s->review;if(s->reviewed)return 0;}
 if(!path||!*path)return 0;
 struct vt_session_config c;
 if(s) {
  c=s->config;
 } else {
  if(vt_session_config_env(&c,NULL,NULL))return -1;
  c.review=path;
 }
 if(paths(&c)) {if(s)s->failed=1;return -1;} /* all selected peers before ANY truncate */
 struct vt_sink raw=VT_SINK_INIT,meta=VT_SINK_INIT;
 const char *mp=s?s->metadata:env("AI_DEBUG_REVIEW_METADATA");
 struct vt_nv16 f=frame(p,w,h);
 struct vt_metadata m={.display_capture_index=display,.display_valid=1,.result_source_index=result,
 .result_valid=!!stamp&&valid,.source_stamp_ns=stamp,.stamp_valid=!!stamp,
 .age_valid=!!stamp&&now>=stamp,.age_ns=stamp&&now>=stamp?now-stamp:0};
 if(s)m.replay=s->replay;
 int rc=vt_sink_open_guarded(&raw,path,s?&s->source:NULL,s?&s->capture:NULL);
 if(!rc)rc=vt_sink_open_guarded(&meta,mp,s?&s->source:NULL,&raw);
 if(!rc)rc=vt_sink_write(&raw,&f);
 if(!rc)rc=vt_sink_metadata(&meta,&m);
 if(vt_sink_close(&meta))rc=-1;
 if(vt_sink_close(&raw))rc=-1;
 if(s) {if(rc)s->failed=1;else s->reviewed=1;}
 return rc?-1:1;
}
