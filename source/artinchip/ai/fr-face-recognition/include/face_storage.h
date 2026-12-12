// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#ifndef FACE_STORAGE_H
#define FACE_STORAGE_H
#include <stdio.h>
#include <sys/stat.h>
#include "face_gallery.h"
struct fr_storage {
    int persistent, root_fd, dir_fd;
    unsigned long mount_id;
    struct stat root_stat, dir_stat;
    char root[4096];
    /* Persistent paths are anchored to the retained directory FD. */
    char gallery_path[4096];
};
/* NULL selects legacy state_root; an empty explicit root is an error. */
int fr_storage_open(struct fr_storage *, const char *persist_root, const char *state_root);
int fr_storage_validate(const struct fr_storage *);
void fr_storage_close(struct fr_storage *);
int fr_storage_save(const struct fr_gallery *, const char *, void *);
int fr_storage_is_mountpoint(const char *root);
/* Parser seam only: production always reads /proc/self/mountinfo. */
int fr_storage_mountinfo(FILE *, const char *root, unsigned long mount_id);
#endif
