// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#include "nv16_latest.h"
#include <stdlib.h>
#include <string.h>
int nv16_latest_open(struct nv16_latest *q,int w,int h) {
 if(!q||q->slot||q->frame||w<=0||h<=0||(w&1)||(size_t)w>SIZE_MAX/(size_t)h/2)return -1;
 *q=(struct nv16_latest){.plane_bytes=(size_t)w*h};
 q->slot=malloc(q->plane_bytes*2);q->frame=malloc(q->plane_bytes*2);
 if(!q->slot||!q->frame) {nv16_latest_close(q);return -1;}return 0;
}
void nv16_latest_close(struct nv16_latest *q) {
 if(!q)return;
 free(q->slot);free(q->frame);*q=(struct nv16_latest){0};
}
int nv16_latest_put(struct nv16_latest *q,const void *y,size_t yn,const void *uv,size_t un,uint32_t seq,uint64_t stamp) {
 if(!q||!q->slot||!y||!uv||yn<q->plane_bytes||un<q->plane_bytes)return -1;
 memcpy(q->slot,y,q->plane_bytes);memcpy(q->slot+q->plane_bytes,uv,q->plane_bytes);
 if(q->pending)q->overwritten++;
 q->seq=seq;q->stamp=stamp;q->pending=1;return 1;
}
int nv16_latest_take(struct nv16_latest *q,uint32_t *seq,uint64_t *stamp) {
 if(!q||!q->pending)return 0;
 unsigned char *spare=q->frame;q->frame=q->slot;q->slot=spare;
 *seq=q->seq;*stamp=q->stamp;q->pending=0;return 1;
}
void nv16_latest_discard(struct nv16_latest *q) {q->pending=0;}
