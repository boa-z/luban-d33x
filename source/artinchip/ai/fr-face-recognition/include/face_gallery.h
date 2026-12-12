// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#ifndef FACE_GALLERY_H
#define FACE_GALLERY_H
#include <stddef.h>
#include <stdint.h>
#define FR_GALLERY_MAGIC "FRGALRY1"
#define FR_GALLERY_MAGIC_SIZE 8U
#define FR_GALLERY_VERSION 1U
#define FR_GALLERY_MAX_PEOPLE 32U
#define FR_GALLERY_ALIAS_MAX 16U
#define FR_GALLERY_EMBEDDING_SIZE 128U
#define FR_GALLERY_FINGERPRINT_SIZE 32U
enum { FR_GALLERY_NORMAL=0, FR_GALLERY_RECOVERY_READ_ONLY=1 };
enum { FR_GALLERY_ERR_OK=0, FR_GALLERY_ERR_STALE=-2, FR_GALLERY_ERR_UNCERTAIN=-4 };
enum { FR_GALLERY_FAIL_NONE=0, FR_GALLERY_FAIL_WRITE=1, FR_GALLERY_FAIL_FSYNC=2, FR_GALLERY_FAIL_RENAME=3, FR_GALLERY_FAIL_DIR_FSYNC=4 };
struct fr_gallery_person { uint32_t person_id; char alias[FR_GALLERY_ALIAS_MAX+1U]; uint8_t enabled; uint8_t sample_count; float embedding[FR_GALLERY_EMBEDDING_SIZE]; };
struct fr_gallery { uint8_t model_fingerprint[FR_GALLERY_FINGERPRINT_SIZE]; uint32_t generation; int mode; size_t count; struct fr_gallery_person people[FR_GALLERY_MAX_PEOPLE]; };
void fr_gallery_init(struct fr_gallery *, const uint8_t[FR_GALLERY_FINGERPRINT_SIZE]);
int fr_gallery_alias_valid(const char *); const struct fr_gallery_person *fr_gallery_find(const struct fr_gallery *,uint32_t);
int fr_gallery_add(struct fr_gallery *,uint32_t,const char *,const float *,size_t); int fr_gallery_remove(struct fr_gallery *,uint32_t); int fr_gallery_rename(struct fr_gallery *,uint32_t,const char *); int fr_gallery_set_enabled(struct fr_gallery *,uint32_t,int);
int fr_gallery_save_atomic(const struct fr_gallery *,const char *); int fr_gallery_load(struct fr_gallery *,const char *,const uint8_t[FR_GALLERY_FINGERPRINT_SIZE]); uint32_t fr_gallery_crc32(const uint8_t *,size_t);
int fr_gallery_mutate_add_atomic(struct fr_gallery *,const char *,uint32_t,uint32_t,const char *,const float *,size_t); void fr_gallery_test_fail_once(int);
#endif
