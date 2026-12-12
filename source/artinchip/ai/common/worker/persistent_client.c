// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#define _POSIX_C_SOURCE 200809L
#include "persistent_client.h"
#include "worker_protocol.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
_Static_assert(ATOMIC_BOOL_LOCK_FREE==2,"cancel must be signal-safe and lock-free");
static uint64_t now_ms(void) {
 struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);
 return (uint64_t)t.tv_sec*1000+(uint64_t)t.tv_nsec/1000000;
}
void pw_cancel(struct pw_client *c) { if(c)atomic_store(&c->cancelled,true); }
static int transfer(struct pw_client *c,void *buf,size_t n,int writing,uint64_t end) {
 unsigned char *p=buf;
 while(n) {
  if(atomic_load(&c->cancelled)) {errno=ECANCELED;return -1;}
  uint64_t now=now_ms();if(now>=end) {errno=ETIMEDOUT;return -1;}
  uint64_t left=end-now;struct pollfd f={c->fd,writing?POLLOUT:POLLIN,0};
  int r=poll(&f,1,left>50?50:(int)left);
  if(r<0&&errno==EINTR)continue;
  if(r<0)return -1;
  if(!r)continue;
  if(atomic_load(&c->cancelled)) {errno=ECANCELED;return -1;}
  ssize_t k=writing?send(c->fd,p,n,MSG_DONTWAIT|MSG_NOSIGNAL):recv(c->fd,p,n,MSG_DONTWAIT);
  if(k<0&&(errno==EINTR||errno==EAGAIN||errno==EWOULDBLOCK))continue;
  if(k<=0) {if(!k)errno=EPIPE;return -1;}
  p+=k;n-=(size_t)k;
 }
 return 0;
}
int pw_stop(struct pw_client *c) {
 if(!c)return 0;
 if(c->fd>=0) {close(c->fd);c->fd=-1;}
 if(c->pid>0) {
  int status;pid_t r;uint64_t end=now_ms()+100;
  (void)kill(c->pid,SIGTERM);
  do {
   r=waitpid(c->pid,&status,WNOHANG);
   if(r==c->pid||(r<0&&errno!=EINTR))break;
   struct timespec t={0,1000000};nanosleep(&t,NULL);
  } while(now_ms()<end);
  if(r==0||(r<0&&errno==EINTR)) {
   (void)kill(c->pid,SIGKILL);
   do {r=waitpid(c->pid,&status,0);}while(r<0&&errno==EINTR);
  }
  c->pid=-1;
 }
 return 0;
}
static int pw_check_start_args(const struct pw_client *c,const char *const argv[],size_t in,size_t count,const size_t *sizes,unsigned ms) {
 size_t total=0;
 if(!c||c->fd>=0||!argv||!argv[0]||!in||in>UINT32_MAX||!count||count>32||!sizes||!ms) {errno=EINVAL;return -1;}
 for(size_t i=0;i<count;i++) {
  if(!sizes[i]||sizes[i]>UINT32_MAX-4u||total>UINT32_MAX-4u-sizes[i]) {errno=EINVAL;return -1;}
  total+=4+sizes[i];
 }
 return 0;
}
/* Child after fork: socket on stdin/stdout, close everything else, exec; report the errno on failure. */
_Noreturn static void pw_exec_child(const char *const argv[],int sock,int report,long maxfd) {
 if(dup2(sock,0)>=0&&dup2(sock,1)>=0) {
  for(int fd=3;fd<maxfd;fd++)if(fd!=report)close(fd);
  execv(argv[0],(char *const *)argv);
 }
 int e=errno;ssize_t sent;
 do {sent=write(report,&e,sizeof e);} while(sent<0&&errno==EINTR);
 _exit(127);
}
int pw_start(struct pw_client *c,const char *const argv[],size_t in,size_t count,const size_t *sizes,unsigned ms) {
 int sv[2],ep[2];
 if(pw_check_start_args(c,argv,in,count,sizes,ms))return -1;
 if(socketpair(AF_UNIX,SOCK_STREAM,0,sv))return -1;
 if(pipe(ep)) {close(sv[0]);close(sv[1]);return -1;}
 if(fcntl(sv[0],F_SETFD,FD_CLOEXEC)<0||fcntl(sv[1],F_SETFD,FD_CLOEXEC)<0||fcntl(ep[1],F_SETFD,FD_CLOEXEC)<0) {
  int e=errno;close(sv[0]);close(sv[1]);close(ep[0]);close(ep[1]);errno=e;return -1;
 }
 long maxfd=sysconf(_SC_OPEN_MAX);if(maxfd<0)maxfd=1024;
 pid_t pid=fork();
 if(pid<0) {int e=errno;close(sv[0]);close(sv[1]);close(ep[0]);close(ep[1]);errno=e;return -1;}
 if(!pid) {
  close(ep[0]);
  pw_exec_child(argv,sv[1],ep[1],maxfd);
 }
 close(sv[1]);close(ep[1]);
 c->fd=sv[0];c->pid=pid;
 int e=0;ssize_t k;do {k=read(ep[0],&e,sizeof e);} while(k<0&&errno==EINTR);
 close(ep[0]);
 if(k!=0) {if(k<0)e=errno;pw_stop(c);errno=e?e:EIO;return -1;}
 c->input_bytes=in;c->output_count=count;c->timeout_ms=ms;c->next_id=0;
 memcpy(c->output_bytes,sizes,count*sizeof *sizes);atomic_store(&c->cancelled,false);
 return 0;
}
int pw_priority(const struct pw_client *c,int priority) {
 return !c||c->pid<=0?-1:setpriority(PRIO_PROCESS,c->pid,priority);
}
int pw_exited(struct pw_client *c) {
 if(!c||c->pid<=0)return 1;
 int status;pid_t r;
 do {r=waitpid(c->pid,&status,WNOHANG);}while(r<0&&errno==EINTR);
 if(r==0)return 0;
 if(r==c->pid||(r<0&&errno==ECHILD)) {
  c->pid=-1;
  if(c->fd>=0)(void)shutdown(c->fd,SHUT_RDWR);
  return 1;
 }
 return 0;
}
int pw_request(struct pw_client *c,uint64_t id,const float *input,size_t in,float *const outputs[],const size_t sizes[]) {
 if(!c||c->fd<0||!input||in!=c->input_bytes||!outputs||!sizes) {errno=EINVAL;return -1;}
 size_t total=0;
 for(size_t i=0;i<c->output_count;i++) {
  if(!outputs[i]||sizes[i]!=c->output_bytes[i]) {errno=EINVAL;return -1;}
  total+=4+sizes[i];
 }
 uint64_t end=now_ms()+c->timeout_ms;
 struct pw_request_header q={{0},1,(uint32_t)in,id};struct pw_response_header h;
 memcpy(q.magic,PW_REQ_MAGIC,8);
 if(transfer(c,&q,sizeof q,1,end)||transfer(c,(void *)input,in,1,end)||transfer(c,&h,sizeof h,0,end))goto fail;
 if(memcmp(h.magic,PW_RESP_MAGIC,8)||h.version!=1||h.status!=0||h.request_id!=id||h.output_count!=c->output_count||h.payload_bytes!=total) {errno=EPROTO;goto fail;}
 for(size_t i=0;i<c->output_count;i++) {
  uint32_t bytes;
  if(transfer(c,&bytes,4,0,end))goto fail;
  if(bytes!=sizes[i]) {errno=EPROTO;goto fail;}
  if(transfer(c,outputs[i],bytes,0,end))goto fail;
 }
 return 0;
fail:
 {int e=errno;atomic_store(&c->cancelled,true);(void)shutdown(c->fd,SHUT_RDWR);errno=e;return -1;}
}
