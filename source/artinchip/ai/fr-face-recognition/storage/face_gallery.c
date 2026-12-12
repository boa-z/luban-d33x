// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#define _POSIX_C_SOURCE 200809L
#include "face_gallery.h"
#include "fr_string.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#define HS (8U+4U+4U+4U+32U)
#define RS (4U+1U+1U+16U+4U*128U)
static int fail_stage;
void fr_gallery_test_fail_once(int s) {fail_stage=s;}
static void put(uint8_t*p,uint32_t v) {p[0]=v;p[1]=v>>8;p[2]=v>>16;p[3]=v>>24;}
static uint32_t get(const uint8_t*p) {return p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
uint32_t fr_gallery_crc32(const uint8_t*d,size_t n) {uint32_t c=~0U;for(size_t i=0;i<n;i++) {c^=d[i];for(int b=0;b<8;b++)c=(c>>1)^(0xedb88320U&-(c&1));}return ~c;}
void fr_gallery_init(struct fr_gallery*g,const uint8_t f[FR_GALLERY_FINGERPRINT_SIZE]) {if(!g)return;memset(g,0,sizeof(*g));if(f)memcpy(g->model_fingerprint,f,32);g->mode=FR_GALLERY_NORMAL;}
int fr_gallery_alias_valid(const char*a) {size_t n;if(!a)return 0;n=strlen(a);if(!n||n>16)return 0;for(size_t i=0;i<n;i++)if(!((a[i]>='A'&&a[i]<='Z')||(a[i]>='a'&&a[i]<='z')||(a[i]>='0'&&a[i]<='9')||a[i]=='_'||a[i]=='-'))return 0;return 1;}
const struct fr_gallery_person*fr_gallery_find(const struct fr_gallery*g,uint32_t id) {if(!g||!id)return NULL;for(size_t i=0;i<g->count;i++)if(g->people[i].person_id==id)return &g->people[i];return NULL;}
static int norm(const float*s,size_t n,float*r) {double z;if(!s||!n||n>255)return -1;memset(r,0,512);for(size_t j=0;j<n;j++) {z=0;for(size_t i=0;i<128;i++) {if(!isfinite(s[j*128+i]))return -1;z+=(double)s[j*128+i]*s[j*128+i];}if(z<1e-12)return -1;z=sqrt(z);for(size_t i=0;i<128;i++)r[i]+=s[j*128+i]/(float)z;}z=0;for(size_t i=0;i<128;i++)z+=(double)r[i]*r[i];if(z<1e-12)return -1;z=sqrt(z);for(size_t i=0;i<128;i++)r[i]/=(float)z;return 0;}
int fr_gallery_add(struct fr_gallery*g,uint32_t id,const char*a,const float*s,size_t n) {struct fr_gallery_person*p;if(!g||g->mode||!id||!fr_gallery_alias_valid(a)||g->count>=32||fr_gallery_find(g,id))return -1;for(size_t i=0;i<g->count;i++)if(!strncmp(g->people[i].alias,a,sizeof(g->people[i].alias)))return -1;p=&g->people[g->count];memset(p,0,sizeof(*p));if(norm(s,n,p->embedding)<0)return -1;p->person_id=id;p->enabled=1;p->sample_count=(uint8_t)n;fr_copy(p->alias,sizeof(p->alias),a);g->count++;return 0;}
int fr_gallery_remove(struct fr_gallery*g,uint32_t id) {if(!g||g->mode)return -1;for(size_t i=0;i<g->count;i++)if(g->people[i].person_id==id) {memmove(&g->people[i],&g->people[i+1],(g->count-i-1)*sizeof(g->people[0]));g->count--;return 0;}return -1;}
int fr_gallery_rename(struct fr_gallery*g,uint32_t id,const char*a) {if(!g||g->mode||!fr_gallery_alias_valid(a))return -1;for(size_t i=0;i<g->count;i++)if(!strncmp(g->people[i].alias,a,sizeof(g->people[i].alias))&&g->people[i].person_id!=id)return -1;for(size_t i=0;i<g->count;i++)if(g->people[i].person_id==id) {fr_copy(g->people[i].alias,sizeof(g->people[i].alias),a);return 0;}return -1;}
int fr_gallery_set_enabled(struct fr_gallery*g,uint32_t id,int e) {if(!g||g->mode||(e!=0&&e!=1))return -1;for(size_t i=0;i<g->count;i++)if(g->people[i].person_id==id) {g->people[i].enabled=(uint8_t)e;return 0;}return -1;}
static int enc(const struct fr_gallery*g,uint8_t**out,size_t*n) {if(!g||g->count>32)return -1;*n=HS+g->count*RS+4;*out=calloc(1,*n);if(!*out)return -1;memcpy(*out,"FRGALRY1",8);put(*out+8,1);put(*out+12,(uint32_t)g->count);put(*out+16,g->generation);memcpy(*out+20,g->model_fingerprint,32);for(size_t j=0;j<g->count;j++) {uint8_t*p=*out+HS+j*RS;const struct fr_gallery_person*x=&g->people[j];put(p,x->person_id);p[4]=x->enabled;p[5]=x->sample_count;memcpy(p+6,x->alias,strlen(x->alias));for(size_t i=0;i<128;i++) {uint32_t u;memcpy(&u,&x->embedding[i],4);put(p+22+4*i,u);}}put(*out+*n-4,fr_gallery_crc32(*out,*n-4));return 0;}
static int wr(int fd,const uint8_t*b,size_t n) {while(n) {ssize_t k=write(fd,b,n);if(k<=0)return -1;b+=k;n-=(size_t)k;}return 0;}
int fr_gallery_save_atomic(const struct fr_gallery *g, const char *path)
{
    uint8_t *b = NULL;
    size_t n;
    char *temporary = NULL, *directory = NULL, *slash;
    int fd = -1, dir = -1, result = -1, temporary_created = 0;
    if (!path || enc(g, &b, &n) < 0) goto done;
    directory = strdup(path);
    temporary = malloc(strlen(path) + 32);
    if (!directory || !temporary) goto done;
    slash = strrchr(directory, '/');
    if (slash) *slash = 0;
    /* Resolve/open the directory before replacing the committed file. */
    dir = open(slash ? (*directory ? directory : "/") : ".", O_RDONLY | O_DIRECTORY);
    if (dir < 0) goto done;
    snprintf(temporary, strlen(path) + 32, "%s.tmp.%ld", path, (long)getpid());
    fd = open(temporary, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) goto done;
    temporary_created = 1;
    if (fail_stage == FR_GALLERY_FAIL_WRITE || wr(fd, b, n) < 0) goto done;
    if (fail_stage == FR_GALLERY_FAIL_FSYNC || fsync(fd) < 0) goto done;
    if (close(fd) < 0) { fd = -1; goto done; }
    fd = -1;
    if (fail_stage == FR_GALLERY_FAIL_RENAME || rename(temporary, path) < 0) goto done;
    /* After rename, failure means uncertain durability, not an aborted write. */
    result = FR_GALLERY_ERR_UNCERTAIN;
    if (fail_stage == FR_GALLERY_FAIL_DIR_FSYNC || fsync(dir) < 0) goto done;
    result = 0;
done:
    if (fd >= 0) close(fd);
    if (dir >= 0) close(dir);
    if (temporary_created && result == -1) unlink(temporary);
    free(temporary);
    free(directory);
    free(b);
    fail_stage = 0;
    return result;
}
/* Parse and validate person record j; earlier records must already be loaded into tmp. */
static int gallery_load_person(struct fr_gallery *tmp, size_t j, uint8_t *p)
{
    struct fr_gallery_person *x = &tmp->people[j];
    double en = 0;

    x->person_id = get(p);
    x->enabled = p[4];
    x->sample_count = p[5];
    memcpy(x->alias, p + 6, 16);
    x->alias[16] = 0;
    if (!x->person_id || !fr_gallery_alias_valid(x->alias) || x->enabled > 1 || !x->sample_count)
        return -1;
    for (size_t i = 0; i < 128; i++) {
        uint32_t u = get(p + 22 + 4 * i);
        memcpy(&x->embedding[i], &u, 4);
        if (!isfinite(x->embedding[i]))
            return -1;
    }
    for (size_t i = 0; i < 128; i++)
        en += (double)x->embedding[i] * x->embedding[i];
    if (en < .999 || en > 1.001)
        return -1;
    for (size_t i = 0; i < j; i++)
        if (tmp->people[i].person_id == x->person_id || !strncmp(tmp->people[i].alias, x->alias, sizeof(x->alias)))
            return -1;
    return 0;
}
int fr_gallery_load(struct fr_gallery*g,const char*path,const uint8_t f[FR_GALLERY_FINGERPRINT_SIZE]) {int fd=-1;struct stat st;uint8_t*b;ssize_t n;uint32_t c;struct fr_gallery tmp;if(!g||!path||!f) {return -1;}fr_gallery_init(&tmp,f);fd=open(path,O_RDONLY|O_NOFOLLOW);if(fd<0||fstat(fd,&st)<0||!S_ISREG(st.st_mode)||st.st_size<HS+4||st.st_size>HS+32*RS+4)goto badfd;b=malloc((size_t)st.st_size);if(!b)goto badfd;n=read(fd,b,(size_t)st.st_size);close(fd);fd=-1;if(n!=st.st_size||memcmp(b,"FRGALRY1",8)||get(b+8)!=1||memcmp(b+20,f,32)||get(b+12)>32||(size_t)st.st_size!=HS+(size_t)get(b+12)*RS+4||get(b+st.st_size-4)!=fr_gallery_crc32(b,(size_t)st.st_size-4))goto bad;tmp.generation=get(b+16);c=get(b+12);for(size_t j=0;j<c;j++) {if(gallery_load_person(&tmp,j,b+HS+j*RS))goto bad;}tmp.count=c;free(b);*g=tmp;return 0;bad:free(b);badfd:if(fd>=0)close(fd);g->mode=FR_GALLERY_RECOVERY_READ_ONLY;return -1;}
int fr_gallery_mutate_add_atomic(struct fr_gallery*g,const char*p,uint32_t expected,uint32_t id,const char*a,const float*s,size_t n) {struct fr_gallery copy;int result;if(!g||g->mode||g->generation!=expected)return FR_GALLERY_ERR_STALE;copy=*g;if(fr_gallery_add(&copy,id,a,s,n)<0)return -1;copy.generation=expected+1;result=fr_gallery_save_atomic(&copy,p);if(result<0) {if(result==FR_GALLERY_ERR_UNCERTAIN)g->mode=FR_GALLERY_RECOVERY_READ_ONLY;return result;}*g=copy;return 0;}
