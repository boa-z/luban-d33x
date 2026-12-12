// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#include "live_runtime.h"
#include <signal.h>
#include <stdlib.h>
#include <string.h>
enum { STOPPED, STARTING, RUNNING, STOPPING };
static void buffers_free(struct live_runtime *r) {
 free(r->working);free(r->result);nv16_latest_close(&r->frames);
 r->working=r->result=NULL;
}
static void *worker(void *arg) {
 struct live_runtime *r=arg;
 pthread_mutex_lock(&r->lock);
 while(r->state==RUNNING&&!r->failed) {
  while(r->state==RUNNING&&!r->failed&&(!r->frames.pending||r->callback))pthread_cond_wait(&r->cond,&r->lock);
  if(r->state!=RUNNING||r->failed)break;
  /* Preserve the previous two-buffer/trylock scheduling and 100ms throttle.
   * Consumer owns frame exclusively; producer can only replace slot. */
  uint32_t seq;uint64_t stamp;nv16_latest_take(&r->frames,&seq,&stamp);
  pthread_mutex_unlock(&r->lock);
  memset(r->working,0,r->result_bytes);
  int rc=r->backend.infer(r->backend.context,r->frames.frame,seq,stamp,r->working);
  pthread_mutex_lock(&r->lock);
  if(r->state==RUNNING&&!r->failed) {
   memcpy(r->result,r->working,r->result_bytes);r->cycles++;
   if(rc) {r->failed=1;nv16_latest_discard(&r->frames);}
  }
 }
 pthread_mutex_unlock(&r->lock);return NULL;
}
int live_start(struct live_runtime *r,int w,int h,size_t bytes,uint64_t interval,const struct live_backend *b) {
 sigset_t blocked,previous;
 int masked=0;
 if(!r||!b||!b->open||!b->infer||!b->cancel||!b->close)return -1;
 pthread_mutex_lock(&r->lock);
 if(r->state!=STOPPED) {pthread_mutex_unlock(&r->lock);return -1;}
 r->failed=0;r->state=STARTING;r->backend=*b;
 r->cycles=0;r->interval=interval;
 if(!bytes||nv16_latest_open(&r->frames,w,h))goto invalid;
 r->result_bytes=bytes;
 r->result=calloc(1,bytes);r->working=malloc(bytes);
 if(!r->result||!r->working)goto invalid;
 /* Ctrl+C belongs to the application, not its inference children. Cover
  * eager forks in open AND lazy forks from the new thread. Only SIGINT is
  * added: SIGTERM remains available for bounded backend stop/reap. */
 sigemptyset(&blocked);sigaddset(&blocked,SIGINT);
 if(pthread_sigmask(SIG_BLOCK,&blocked,&previous))goto invalid;
 masked=1;
 if(b->open(b->context))goto backend_fail;
 r->state=RUNNING;
 if(pthread_create(&r->thread,NULL,worker,r))goto backend_fail;
 (void)pthread_sigmask(SIG_SETMASK,&previous,NULL);
 pthread_mutex_unlock(&r->lock);return 0;
backend_fail:
 b->close(b->context);
invalid:
 if(masked)(void)pthread_sigmask(SIG_SETMASK,&previous,NULL);
 buffers_free(r);r->state=STOPPED;r->failed=1;
 pthread_mutex_unlock(&r->lock);return -1;
}
int live_enter(struct live_runtime *r) {
 if(pthread_mutex_trylock(&r->lock))return 0;
 int ok=r->state==RUNNING&&!r->failed&&!r->callback;
 if(ok)r->callback=1;
 pthread_mutex_unlock(&r->lock);return ok;
}
void live_leave(struct live_runtime *r) {
 pthread_mutex_lock(&r->lock);r->callback=0;pthread_cond_broadcast(&r->cond);pthread_mutex_unlock(&r->lock);
}
int live_submit(struct live_runtime *r,const void *y,size_t yn,const void *uv,size_t un,uint32_t seq,uint64_t stamp) {
 if(pthread_mutex_trylock(&r->lock))return 0;
 int rc=-1;
 if(r->state!=RUNNING||r->failed)goto done;
 if(!y||!uv||yn<r->frames.plane_bytes||un<r->frames.plane_bytes) {r->failed=1;pthread_cond_broadcast(&r->cond);goto done;}
 rc=0;if(stamp<r->frames.stamp||stamp-r->frames.stamp<r->interval)goto done;
 rc=nv16_latest_put(&r->frames,y,yn,uv,un,seq,stamp);pthread_cond_signal(&r->cond);
done:
 pthread_mutex_unlock(&r->lock);return rc;
}
int live_snapshot(struct live_runtime *r,void *out) {
 if(pthread_mutex_trylock(&r->lock))return 1;
 int rc=r->failed?-1:0;
 if(out&&r->result)memcpy(out,r->result,r->result_bytes);
 pthread_mutex_unlock(&r->lock);return rc;
}
void live_report_error(struct live_runtime *r) {
 pthread_mutex_lock(&r->lock);
 r->failed=1;nv16_latest_discard(&r->frames);
 if(r->result)memset(r->result,0,r->result_bytes);
 pthread_cond_broadcast(&r->cond);pthread_mutex_unlock(&r->lock);
}
int live_failed(struct live_runtime *r) {pthread_mutex_lock(&r->lock);int f=r->failed;pthread_mutex_unlock(&r->lock);return f;}
void live_stop(struct live_runtime *r) {
 pthread_mutex_lock(&r->lock);
 while(r->state==STOPPING)pthread_cond_wait(&r->cond,&r->lock);
 if(r->state==STOPPED) {pthread_mutex_unlock(&r->lock);return;}
 r->state=STOPPING;nv16_latest_discard(&r->frames);pthread_cond_broadcast(&r->cond);
 pthread_mutex_unlock(&r->lock);
 r->backend.cancel(r->backend.context);
 pthread_join(r->thread,NULL);
 pthread_mutex_lock(&r->lock);
 while(r->callback)pthread_cond_wait(&r->cond,&r->lock);
 r->backend.close(r->backend.context);buffers_free(r);r->state=STOPPED;
 pthread_cond_broadcast(&r->cond);pthread_mutex_unlock(&r->lock);
}
