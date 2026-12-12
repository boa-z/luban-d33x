// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#define _GNU_SOURCE
#include "face_storage.h"
#include "fr_string.h"
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/statvfs.h>
#include <unistd.h>

static int decode(char *s)
{
    char *d = s;
    while (*s) {
        if (*s == '\\') {
            if (strlen(s) < 4 || s[1] < '0' || s[1] > '7' ||
                s[2] < '0' || s[2] > '7' || s[3] < '0' || s[3] > '7') return -1;
            int ch = (s[1]-'0')*64 + (s[2]-'0')*8 + s[3]-'0';
            if (ch != 32 && ch != 9 && ch != 10 && ch != 92) return -1;
            *d++ = (char)ch; s += 4;
        } else {
            *d++ = *s++;
        }
    }
    *d = 0;
    return 0;
}
static int rw_option(const char *s)
{
    return !strncmp(s, "rw,", 3) || !fr_strcmp(s, "rw");
}
int fr_storage_mountinfo(FILE *f, const char *root, unsigned long id)
{
    char *line = NULL;
    size_t capacity = 0;
    int result = -1;
    while (getline(&line, &capacity, f) >= 0) {
        char *sep = strstr(line, " - "), *save = NULL, *v[6], *fs, *source, *opts;
        if (!sep) continue;
        *sep = 0;
        size_t n;
        for (n = 0; n < 6; ++n) {
            v[n] = strtok_r(n ? NULL : line, " ", &save);
            if (!v[n]) break;
        }
        if (n != 6 || strtoul(v[0], NULL, 10) != id || decode(v[4]) || fr_strcmp(v[4], root)) continue;
        fs = strtok_r(sep + 3, " \n", &save);
        source = strtok_r(NULL, " \n", &save);
        opts = strtok_r(NULL, " \n", &save);
        /* Deliberate allowlist: no network, pseudo, overlay or volatile FS. */
        if (fs && source && opts && rw_option(v[5]) && rw_option(opts) &&
            (!fr_strcmp(fs,"ext4") || !fr_strcmp(fs,"ext3") || !fr_strcmp(fs,"ext2") ||
             !fr_strcmp(fs,"ubifs") || !fr_strcmp(fs,"jffs2") || !fr_strcmp(fs,"f2fs") ||
             !fr_strcmp(fs,"xfs") || !fr_strcmp(fs,"btrfs"))) result = 0;
        break;
    }
    free(line);
    return result;
}
/* Walk every component with O_NOFOLLOW; reject noncanonical spelling. */
static int open_root(const char *path)
{
    char copy[4096], *part, *save;
    int fd, next;
    size_t n = strlen(path);
    if (n < 2 || n >= sizeof(copy) || path[0] != '/' || path[n-1] == '/' || strstr(path,"//")) return -1;
    FR_COPY(copy, path);
    fd = open("/", O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    for (part = strtok_r(copy,"/",&save); part; part = strtok_r(NULL,"/",&save)) {
        if (!fr_strcmp(part,".") || !fr_strcmp(part,"..")) { close(fd); return -1; }
        next = openat(fd,part,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
        close(fd); fd = next;
        if (fd < 0) return -1;
    }
    return fd;
}
static unsigned long fd_mount(int fd)
{
    char path[64], line[256], *end, *value;
    unsigned long id = 0;
    snprintf(path,sizeof(path),"/proc/self/fdinfo/%d",fd);
    FILE *f = fopen(path,"r");
    if (!f) return 0;
    while (fgets(line,sizeof(line),f)) {
        if (strncmp(line,"mnt_id:",7)) continue;
        value = line + 7;
        while (*value == ' ' || *value == '\t') value++;
        errno = 0;
        id = strtoul(value,&end,10);
        if (!errno && end != value && (*end == '\n' || *end == '\0')) break;
        id = 0;
    }
    fclose(f); return id;
}
int fr_storage_is_mountpoint(const char *root)
{
    unsigned long mount_id;
    FILE *f;
    int fd, result;

    fd = open_root(root);
    if (fd < 0)
        return 0;
    mount_id = fd_mount(fd);
    close(fd);
    if (!mount_id)
        return 0;
    f = fopen("/proc/self/mountinfo", "r");
    if (!f)
        return 0;
    result = fr_storage_mountinfo(f, root, mount_id) == 0;
    fclose(f);
    return result;
}
static int same(const struct stat *a, const struct stat *b)
{ return a->st_dev == b->st_dev && a->st_ino == b->st_ino; }
static int writable(int fd)
{
    struct statvfs v;
    struct stat st;
    return fstatvfs(fd,&v) == 0 && !(v.f_flag & ST_RDONLY) &&
        fstat(fd,&st) == 0 && (st.st_mode & 0222) && faccessat(fd,".",W_OK,AT_EACCESS) == 0;
}
int fr_storage_validate(const struct fr_storage *s)
{
    struct stat st, system_root;
    int fd, ok;
    if (!s->persistent) return 0;
    fd = open_root(s->root);
    if (fd < 0) return -1;
    /* A bind mount of a system directory is not an independent data area. */
    ok = fstat(fd,&st) == 0 && stat("/",&system_root) == 0 &&
        st.st_dev != system_root.st_dev && same(&st,&s->root_stat) &&
        fd_mount(fd) == s->mount_id && writable(fd);
    close(fd);
    if (!ok) return -1;
    FILE *f = fopen("/proc/self/mountinfo","r");
    if (!f) return -1;
    ok = fr_storage_mountinfo(f,s->root,s->mount_id) == 0;
    fclose(f);
    if (!ok) return -1;
    if (s->dir_fd >= 0) {
        if (fstatat(s->root_fd,"fr-face-recognition",&st,AT_SYMLINK_NOFOLLOW) < 0 ||
            !S_ISDIR(st.st_mode) || !same(&st,&s->dir_stat) ||
            fd_mount(s->dir_fd) != s->mount_id || !writable(s->dir_fd)) return -1;
    }
    return 0;
}
void fr_storage_close(struct fr_storage *s)
{
    if (s->dir_fd >= 0) close(s->dir_fd);
    if (s->root_fd >= 0) close(s->root_fd);
    s->dir_fd = s->root_fd = -1;
}
int fr_storage_open(struct fr_storage *s, const char *root, const char *legacy)
{
    memset(s,0,sizeof(*s)); s->root_fd = s->dir_fd = -1;
    if (!root) {
        if (!legacy || snprintf(s->gallery_path,sizeof(s->gallery_path),"%s/gallery.bin",legacy) >= (int)sizeof(s->gallery_path)) return -1;
        return mkdir(legacy,0700) == 0 || errno == EEXIST ? 0 : -1;
    }
    s->persistent = 1;
    s->root_fd = open_root(root);
    if (s->root_fd < 0) return -1;
    FR_COPY(s->root, root);
    s->mount_id = fd_mount(s->root_fd);
    if (!s->mount_id || fstat(s->root_fd,&s->root_stat) < 0 || fr_storage_validate(s) < 0) goto fail;
    /* All mutation is relative to pinned mount FD: never fall back to rootfs. */
    if (mkdirat(s->root_fd,"fr-face-recognition",0700) < 0 && errno != EEXIST) goto fail;
    s->dir_fd = openat(s->root_fd,"fr-face-recognition",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    if (s->dir_fd < 0 || fstat(s->dir_fd,&s->dir_stat) < 0 ||
        (s->dir_stat.st_mode & 0777) != 0700 || flock(s->dir_fd,LOCK_EX|LOCK_NB) < 0 ||
        fr_storage_validate(s) < 0 || fsync(s->root_fd) < 0) goto fail;
    snprintf(s->gallery_path,sizeof(s->gallery_path),"/proc/self/fd/%d/gallery.bin",s->dir_fd);
    return 0;
fail:
    fr_storage_close(s); return -1;
}
int fr_storage_save(const struct fr_gallery *g, const char *path, void *opaque)
{
    struct fr_storage *s = opaque;
    if (!s || fr_strcmp(path,s->gallery_path) || fr_storage_validate(s) < 0) return -1;
    return fr_gallery_save_atomic(g,s->gallery_path);
}
