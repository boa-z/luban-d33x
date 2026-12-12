// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#define _POSIX_C_SOURCE 200809L
#include "face_control.h"
#include "fr_string.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/time.h>
#include <unistd.h>

#define RESPONSE_MAX 65536U
#define IO_TIMEOUT_SECONDS 5

struct parsed_command {
    char storage[FR_CONTROL_LINE_MAX + 1U];
    char *word[6];
    size_t count;
};

struct sha256 {
    uint32_t state[8];
    uint64_t bits;
    uint8_t block[64];
    size_t used;
};

static int respond(char *out, size_t size, const char *format, ...)
{
    va_list args;
    int length;

    va_start(args, format);
    length = vsnprintf(out, size, format, args);
    va_end(args);
    if (length < 0 || (size_t)length >= size)
        return -1;
    return strncmp(out, "OK ", 3U) == 0 ? 0 : -1;
}

static void fingerprint_hex(const uint8_t fingerprint[32], char hex[65])
{
    static const char digits[] = "0123456789abcdef";
    size_t i;

    for (i = 0; i < 32U; ++i) {
        hex[2U * i] = digits[fingerprint[i] >> 4];
        hex[2U * i + 1U] = digits[fingerprint[i] & 15U];
    }
    hex[64] = '\0';
}

static int default_save(const struct fr_gallery *gallery, const char *path,
                        void *opaque)
{
    (void)opaque;
    return fr_gallery_save_atomic(gallery, path);
}

int fr_control_init(struct fr_control *control, struct fr_gallery *gallery,
                    const char *gallery_path)
{
    if (control == NULL)
        return -1;
    memset(control, 0, sizeof(*control));
    control->gallery = gallery;
    control->gallery_path = gallery_path;
    control->save_fn = default_save;
    if (pthread_mutex_init(&control->gallery_publish_mutex, NULL) != 0)
        return -1;
    if (pthread_mutex_init(&control->gallery_writer_mutex, NULL) != 0) {
        (void)pthread_mutex_destroy(&control->gallery_publish_mutex);
        return -1;
    }
    if (pthread_mutex_init(&control->enroll_mutex, NULL) != 0) {
        (void)pthread_mutex_destroy(&control->gallery_writer_mutex);
        (void)pthread_mutex_destroy(&control->gallery_publish_mutex);
        return -1;
    }
    control->initialized = 1;
    return 0;
}

int fr_control_init_storage(struct fr_control *control, struct fr_gallery *gallery,
                            struct fr_storage *storage)
{
    if (!storage || fr_storage_validate(storage) < 0 ||
        fr_control_init(control, gallery, storage->gallery_path) < 0)
        return -1;
    control->storage = storage;
    return 0;
}

void fr_control_destroy(struct fr_control *control)
{
    if (control == NULL || !control->initialized)
        return;
    (void)pthread_mutex_destroy(&control->enroll_mutex);
    (void)pthread_mutex_destroy(&control->gallery_writer_mutex);
    (void)pthread_mutex_destroy(&control->gallery_publish_mutex);
    control->initialized = 0;
}

int fr_control_gallery_snapshot(struct fr_control *control,
                                struct fr_gallery *snapshot)
{
    if (control == NULL || snapshot == NULL || control->gallery == NULL ||
        !control->initialized)
        return -1;
    if (pthread_mutex_lock(&control->gallery_publish_mutex) != 0)
        return -1;
    *snapshot = *control->gallery;
    (void)pthread_mutex_unlock(&control->gallery_publish_mutex);
    return 0;
}

int fr_control_enroll_is_active(struct fr_control *control)
{
    int active;

    if (control == NULL || !control->initialized)
        return 0;
    if (pthread_mutex_lock(&control->enroll_mutex) != 0)
        return 0;
    active = control->enroll.phase != FR_ENROLL_IDLE;
    (void)pthread_mutex_unlock(&control->enroll_mutex);
    return active;
}

void fr_control_test_set_save_hook(struct fr_control *control,
                                   fr_control_save_fn save_fn, void *opaque)
{
    if (control == NULL || !control->initialized)
        return;
    (void)pthread_mutex_lock(&control->gallery_writer_mutex);
    control->save_fn = save_fn != NULL ? save_fn : default_save;
    control->save_opaque = opaque;
    (void)pthread_mutex_unlock(&control->gallery_writer_mutex);
}

void fr_control_set_photo_import_hook(struct fr_control *control,
    fr_control_photo_import_fn import_fn, void *opaque)
{
    if (control == NULL || !control->initialized)
        return;
    (void)pthread_mutex_lock(&control->gallery_writer_mutex);
    control->photo_import_fn = import_fn;
    control->photo_import_opaque = opaque;
    (void)pthread_mutex_unlock(&control->gallery_writer_mutex);
}

static int parse_command(const char *line, struct parsed_command *parsed)
{
    size_t length;
    size_t i;
    char *cursor;

    if (line == NULL)
        return -1;
    length = strlen(line);
    if (length < 2U || length > FR_CONTROL_LINE_MAX || line[length - 1U] != '\n')
        return -1;
    for (i = 0; i + 1U < length; ++i) {
        unsigned char ch = (unsigned char)line[i];
        if (ch == 0U || ch == '\r' || ch == '\t' || ch < 0x20U || ch == 0x7fU)
            return -1;
        if (ch == ' ' && (i == 0U || line[i - 1U] == ' ' || i + 2U == length))
            return -1;
    }
    memcpy(parsed->storage, line, length - 1U);
    parsed->storage[length - 1U] = '\0';
    parsed->count = 0U;
    cursor = parsed->storage;
    while (cursor != NULL) {
        char *space;
        if (parsed->count == sizeof(parsed->word) / sizeof(parsed->word[0]))
            return -1;
        parsed->word[parsed->count++] = cursor;
        space = strchr(cursor, ' ');
        if (space == NULL) {
            cursor = NULL;
        } else {
            *space = '\0';
            cursor = space + 1;
        }
    }
    return 0;
}

static int decimal_u32(const char *text, int allow_zero, uint32_t *value)
{
    uint64_t result = 0U;
    size_t i;

    if (text == NULL || text[0] == '\0' || (text[0] == '0' && text[1] != '\0'))
        return -1;
    for (i = 0; text[i] != '\0'; ++i) {
        if (text[i] < '0' || text[i] > '9')
            return -1;
        result = result * 10U + (uint64_t)(text[i] - '0');
        if (result > UINT32_MAX)
            return -1;
    }
    if (!allow_zero && result == 0U)
        return -1;
    *value = (uint32_t)result;
    return 0;
}

static int expected_generation(const char *token, uint32_t *generation)
{
    static const char prefix[] = "expected_generation=";

    if (token == NULL || strncmp(token, prefix, sizeof(prefix) - 1U) != 0)
        return -1;
    return decimal_u32(token + sizeof(prefix) - 1U, 1, generation);
}

static int parse_generation(const char *token, char *out, size_t size,
                            uint32_t *generation)
{
    if (expected_generation(token, generation) < 0)
        return respond(out, size, "ERR ARGS\n");
    return 0;
}

static int require_snapshot_generation(const struct fr_gallery *gallery,
                                       uint32_t expected, char *out, size_t size)
{
    if (expected != gallery->generation)
        return respond(out, size, "ERR STALE_GALLERY generation=%u\n",
                       gallery->generation);
    return 0;
}

static int append(char *out, size_t size, size_t *used, const char *format, ...)
{
    va_list args;
    int length;

    if (*used >= size)
        return -1;
    va_start(args, format);
    length = vsnprintf(out + *used, size - *used, format, args);
    va_end(args);
    if (length < 0 || (size_t)length >= size - *used)
        return -1;
    *used += (size_t)length;
    return 0;
}

static int status_command(struct fr_control *control, char *out, size_t size)
{
    struct fr_gallery gallery;
    char fingerprint[65];

    if (fr_control_gallery_snapshot(control, &gallery) < 0)
        return respond(out, size, "ERR INTERNAL\n");
    fingerprint_hex(gallery.model_fingerprint, fingerprint);
    return respond(out, size,
                   "OK STATUS state=RUNNING generation=%u model_fingerprint=%s count=%zu gallery_mode=%s\n",
                   gallery.generation, fingerprint, gallery.count,
                   gallery.mode == FR_GALLERY_NORMAL ? "NORMAL" : "RECOVERY_READ_ONLY");
}

static int list_command(struct fr_control *control, char *out, size_t size)
{
    struct fr_gallery gallery;
    size_t used = 0U;
    size_t i;
    char fingerprint[65];

    if (fr_control_gallery_snapshot(control, &gallery) < 0)
        return respond(out, size, "ERR INTERNAL\n");
    fingerprint_hex(gallery.model_fingerprint, fingerprint);
    if (append(out, size, &used, "OK LIST generation=%u count=%zu\n",
               gallery.generation, gallery.count) < 0)
        return respond(out, size, "ERR TOO_LARGE\n");
    for (i = 0; i < gallery.count; ++i) {
        const struct fr_gallery_person *person = &gallery.people[i];
        if (append(out, size, &used,
                   "PERSON id=%u alias=%s enabled=%u samples=%u model_fingerprint=%s\n",
                   person->person_id, person->alias, (unsigned)person->enabled,
                   (unsigned)person->sample_count, fingerprint) < 0)
            return respond(out, size, "ERR TOO_LARGE\n");
    }
    if (append(out, size, &used, "END\n") < 0)
        return respond(out, size, "ERR TOO_LARGE\n");
    return 0;
}

static uint32_t rotate_right(uint32_t value, unsigned shift)
{
    return (value >> shift) | (value << (32U - shift));
}

static void sha256_transform(struct sha256 *hash, const uint8_t block[64])
{
    static const uint32_t constants[64] = {
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
        0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
        0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
        0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
        0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
    };
    uint32_t words[64];
    uint32_t a, b, c, d, e, f, g, h;
    size_t i;

    for (i = 0; i < 16U; ++i)
        words[i] = ((uint32_t)block[4U*i] << 24) | ((uint32_t)block[4U*i+1U] << 16) |
                   ((uint32_t)block[4U*i+2U] << 8) | block[4U*i+3U];
    for (i = 16U; i < 64U; ++i) {
        uint32_t x = rotate_right(words[i-15U],7) ^ rotate_right(words[i-15U],18) ^ (words[i-15U] >> 3);
        uint32_t y = rotate_right(words[i-2U],17) ^ rotate_right(words[i-2U],19) ^ (words[i-2U] >> 10);
        words[i] = words[i-16U] + x + words[i-7U] + y;
    }
    a=hash->state[0]; b=hash->state[1]; c=hash->state[2]; d=hash->state[3];
    e=hash->state[4]; f=hash->state[5]; g=hash->state[6]; h=hash->state[7];
    for (i = 0; i < 64U; ++i) {
        uint32_t s1=rotate_right(e,6)^rotate_right(e,11)^rotate_right(e,25);
        uint32_t choice=(e&f)^((~e)&g);
        uint32_t t1=h+s1+choice+constants[i]+words[i];
        uint32_t s0=rotate_right(a,2)^rotate_right(a,13)^rotate_right(a,22);
        uint32_t majority=(a&b)^(a&c)^(b&c);
        uint32_t t2=s0+majority;
        h=g; g=f; f=e; e=d+t1; d=c; c=b; b=a; a=t1+t2;
    }
    hash->state[0]+=a; hash->state[1]+=b; hash->state[2]+=c; hash->state[3]+=d;
    hash->state[4]+=e; hash->state[5]+=f; hash->state[6]+=g; hash->state[7]+=h;
}

static void sha256_bytes(const uint8_t *data, size_t size, char hex[65])
{
    struct sha256 hash = {{0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,
                           0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19},0,{0},0};
    uint8_t digest[32];
    size_t i;
    static const char digits[] = "0123456789abcdef";

    hash.bits = (uint64_t)size * 8U;
    while (size > 0U) {
        size_t take = 64U - hash.used;
        if (take > size) take = size;
        memcpy(hash.block + hash.used, data, take);
        hash.used += take; data += take; size -= take;
        if (hash.used == 64U) { sha256_transform(&hash, hash.block); hash.used = 0U; }
    }
    hash.block[hash.used++] = 0x80U;
    if (hash.used > 56U) {
        memset(hash.block + hash.used, 0, 64U - hash.used);
        sha256_transform(&hash, hash.block); hash.used = 0U;
    }
    memset(hash.block + hash.used, 0, 56U - hash.used);
    for (i = 0; i < 8U; ++i) hash.block[63U-i] = (uint8_t)(hash.bits >> (8U*i));
    sha256_transform(&hash, hash.block);
    for (i = 0; i < 32U; ++i) digest[i] = (uint8_t)(hash.state[i/4U] >> (24U-8U*(i%4U)));
    for (i = 0; i < 32U; ++i) { hex[2U*i]=digits[digest[i] >> 4]; hex[2U*i+1U]=digits[digest[i] & 15U]; }
    hex[64]='\0';
}

static char *base64_encode(const uint8_t *data, size_t size)
{
    static const char table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t length = ((size + 2U) / 3U) * 4U;
    char *result = malloc(length + 1U);
    size_t input = 0U, output = 0U;
    if (result == NULL) return NULL;
    while (input < size) {
        uint32_t value = (uint32_t)data[input++] << 16;
        int have_second = input < size;
        if (have_second) value |= (uint32_t)data[input++] << 8;
        int have_third = input < size;
        if (have_third) value |= data[input++];
        result[output++]=table[(value>>18)&63U]; result[output++]=table[(value>>12)&63U];
        result[output++]=have_second?table[(value>>6)&63U]:'=';
        result[output++]=have_third?table[value&63U]:'=';
    }
    result[output]='\0'; return result;
}

static int read_file(const char *path, uint8_t **data, size_t *size)
{
    int fd;
    struct stat stat_buffer;
    size_t used = 0U;

    fd = open(path, O_RDONLY | O_NOFOLLOW);
    if (fd < 0 || fstat(fd, &stat_buffer) < 0 || !S_ISREG(stat_buffer.st_mode) || stat_buffer.st_size < 0) {
        if (fd >= 0) close(fd);
        return -1;
    }
    *size = (size_t)stat_buffer.st_size;
    *data = malloc(*size == 0U ? 1U : *size);
    if (*data == NULL) { close(fd); return -1; }
    while (used < *size) {
        ssize_t got = read(fd, *data + used, *size - used);
        if (got <= 0) { free(*data); close(fd); return -1; }
        used += (size_t)got;
    }
    if (close(fd) < 0) { free(*data); return -1; }
    return 0;
}

static int snapshot_command(struct fr_control *control, char *out, size_t size)
{
    uint8_t *data = NULL;
    size_t bytes = 0U, used = 0U;
    char digest[65], fingerprint[65];
    char *encoded = NULL;
    struct fr_gallery current;
    struct fr_gallery loaded;

    if (fr_control_gallery_snapshot(control, &current) < 0)
        return respond(out, size, "ERR INTERNAL\n");
    fingerprint_hex(current.model_fingerprint, fingerprint);
    if (current.generation == 0U &&
        (control->gallery_path == NULL || access(control->gallery_path, F_OK) != 0)) {
        sha256_bytes((const uint8_t *)"", 0U, digest);
        return respond(out, size,
            "OK SNAPSHOT generation=0 model_fingerprint=%s bytes=0 sha256=%s state=NO_PREVIOUS_GALLERY\nEND\n",
            fingerprint, digest);
    }
    if (control->gallery_path == NULL ||
        fr_gallery_load(&loaded, control->gallery_path, current.model_fingerprint) < 0 ||
        loaded.generation != current.generation ||
        read_file(control->gallery_path, &data, &bytes) < 0)
        return respond(out, size, "ERR SNAPSHOT_UNAVAILABLE\n");
    sha256_bytes(data, bytes, digest);
    encoded = base64_encode(data, bytes);
    free(data);
    if (encoded == NULL) return respond(out, size, "ERR INTERNAL\n");
    if (append(out,size,&used,"OK SNAPSHOT generation=%u model_fingerprint=%s bytes=%zu sha256=%s\n",
               loaded.generation,fingerprint,bytes,digest)<0 ||
        append(out,size,&used,"DATA_BASE64 %s\nEND\n",encoded)<0) {
        free(encoded); return respond(out,size,"ERR TOO_LARGE\n");
    }
    free(encoded); return 0;
}

static const char *enroll_phase_name(enum fr_enroll_phase phase)
{
    if (phase == FR_ENROLL_COLLECTING)
        return "WAITING";
    if (phase == FR_ENROLL_COMMITTING)
        return "COMMITTING";
    return "IDLE";
}

static int enroll_status(struct fr_control *control, char *out, size_t size)
{
    struct fr_enroll_state enroll;
    const char *reason;
    size_t required;

    if (pthread_mutex_lock(&control->enroll_mutex) != 0)
        return respond(out, size, "ERR INTERNAL\n");
    enroll = control->enroll;
    (void)pthread_mutex_unlock(&control->enroll_mutex);
    reason = enroll.reason[0] ? enroll.reason : "NONE";
    required = enroll.phase == FR_ENROLL_IDLE ? 0U : enroll.target_samples;
    return respond(out, size, "OK ENROLL state=%s reason=%s accepted=%zu required=%zu\n",
                   enroll_phase_name(enroll.phase), reason, enroll.accepted, required);
}

static int enroll_begin(struct fr_control *control, struct parsed_command *command,
                        char *out, size_t size)
{
    struct fr_gallery gallery;
    uint32_t id, generation = 0U, samples;
    int checked;

    if (command->count != 5U || decimal_u32(command->word[1], 0, &id) < 0 ||
        !fr_gallery_alias_valid(command->word[2]) ||
        decimal_u32(command->word[3], 0, &samples) < 0 ||
        samples != FR_ENROLL_MAX_SAMPLES)
        return respond(out, size, "ERR ARGS\n");
    checked = parse_generation(command->word[4], out, size, &generation);
    if (checked < 0)
        return checked;
    if (fr_control_gallery_snapshot(control, &gallery) < 0)
        return respond(out, size, "ERR INTERNAL\n");
    checked = require_snapshot_generation(&gallery, generation, out, size);
    if (checked < 0)
        return checked;
    if (fr_gallery_find(&gallery, id) != NULL)
        return respond(out, size, "ERR PERSON_EXISTS\n");

    if (pthread_mutex_lock(&control->enroll_mutex) != 0)
        return respond(out, size, "ERR INTERNAL\n");
    if (control->enroll.phase != FR_ENROLL_IDLE) {
        (void)pthread_mutex_unlock(&control->enroll_mutex);
        return respond(out, size, "ERR ENROLL_ACTIVE\n");
    }
    ++control->enroll.epoch;
    control->enroll.phase = FR_ENROLL_COLLECTING;
    control->enroll.base_generation = generation;
    control->enroll.person_id = id;
    control->enroll.target_samples = samples;
    control->enroll.accepted = 0U;
    control->enroll.started_ms = 0U;
    control->enroll.last_sample_ms = 0U;
    FR_COPY(control->enroll.alias, command->word[2]);
    FR_COPY(control->enroll.reason, "WAITING");
    (void)pthread_mutex_unlock(&control->enroll_mutex);
    return respond(out, size,
                   "OK ENROLL state=WAITING reason=WAITING accepted=0 required=%u\n",
                   samples);
}

static int enroll_cancel(struct fr_control *control, struct parsed_command *command,
                         char *out, size_t size)
{
    struct fr_gallery gallery;
    uint32_t generation = 0U;
    int checked;

    if (command->count != 2U)
        return respond(out, size, "ERR ARGS\n");
    checked = parse_generation(command->word[1], out, size, &generation);
    if (checked < 0)
        return checked;
    if (fr_control_gallery_snapshot(control, &gallery) < 0)
        return respond(out, size, "ERR INTERNAL\n");
    checked = require_snapshot_generation(&gallery, generation, out, size);
    if (checked < 0)
        return checked;

    if (pthread_mutex_lock(&control->enroll_mutex) != 0)
        return respond(out, size, "ERR INTERNAL\n");
    if (control->enroll.phase == FR_ENROLL_COMMITTING) {
        (void)pthread_mutex_unlock(&control->enroll_mutex);
        return respond(out, size, "ERR BUSY\n");
    }
    if (control->enroll.phase == FR_ENROLL_IDLE) {
        (void)pthread_mutex_unlock(&control->enroll_mutex);
        return respond(out, size, "ERR NO_ENROLL\n");
    }
    ++control->enroll.epoch;
    control->enroll.phase = FR_ENROLL_IDLE;
    control->enroll.accepted = 0U;
    control->enroll.target_samples = 0U;
    FR_COPY(control->enroll.reason, "CANCELLED");
    (void)pthread_mutex_unlock(&control->enroll_mutex);
    return respond(out, size, "OK ENROLL state=CANCELLED generation=%u\n", generation);
}

enum gallery_mutation {
    GALLERY_RENAME,
    GALLERY_ENABLE,
    GALLERY_DISABLE,
    GALLERY_DELETE,
    GALLERY_ENROLL
};

enum gallery_transaction_result {
    GALLERY_TRANSACTION_READ_ONLY = -5,
    GALLERY_TRANSACTION_INVALID = -3,
    GALLERY_TRANSACTION_SAVE_FAILED = -1
};

struct enroll_commit {
    uint32_t person_id;
    char alias[FR_GALLERY_ALIAS_MAX + 1U];
    size_t sample_count;
    float samples[FR_ENROLL_MAX_SAMPLES][FR_GALLERY_EMBEDDING_SIZE];
};

static int gallery_transaction(struct fr_control *control,
                               enum gallery_mutation mutation,
                               uint32_t expected, uint32_t person_id,
                               const char *alias,
                               const struct enroll_commit *enroll,
                               uint32_t *published_generation)
{
    struct fr_gallery copy;
    int changed = -1;
    int result = -1;

    if (pthread_mutex_lock(&control->gallery_writer_mutex) != 0)
        return -1;
    if (fr_control_gallery_snapshot(control, &copy) < 0)
        goto done;
    if (copy.mode != FR_GALLERY_NORMAL) {
        result = GALLERY_TRANSACTION_READ_ONLY;
        goto done;
    }
    if (copy.generation != expected) {
        result = FR_GALLERY_ERR_STALE;
        goto done;
    }

    switch (mutation) {
    case GALLERY_RENAME:
        changed = fr_gallery_rename(&copy, person_id, alias);
        break;
    case GALLERY_ENABLE:
        changed = fr_gallery_set_enabled(&copy, person_id, 1);
        break;
    case GALLERY_DISABLE:
        changed = fr_gallery_set_enabled(&copy, person_id, 0);
        break;
    case GALLERY_DELETE:
        changed = fr_gallery_remove(&copy, person_id);
        break;
    case GALLERY_ENROLL:
        changed = fr_gallery_add(&copy, enroll->person_id, enroll->alias,
                                 &enroll->samples[0][0], enroll->sample_count);
        break;
    }
    if (changed < 0) {
        result = GALLERY_TRANSACTION_INVALID;
        goto done;
    }
    copy.generation = expected + 1U;
    if (control->gallery_path == NULL ||
        (control->storage && fr_storage_validate(control->storage) < 0)) {
        result = GALLERY_TRANSACTION_SAVE_FAILED;
        goto done;
    }
    result = control->save_fn(&copy, control->gallery_path, control->save_opaque);
    if (result == FR_GALLERY_ERR_UNCERTAIN) {
        if (pthread_mutex_lock(&control->gallery_publish_mutex) == 0) {
            control->gallery->mode = FR_GALLERY_RECOVERY_READ_ONLY;
            (void)pthread_mutex_unlock(&control->gallery_publish_mutex);
        }
        goto done;
    }
    if (result < 0) {
        result = GALLERY_TRANSACTION_SAVE_FAILED;
        goto done;
    }
    result = -1;

    if (pthread_mutex_lock(&control->gallery_publish_mutex) != 0)
        goto done;
    if (control->gallery->generation == expected) {
        *control->gallery = copy;
        if (published_generation != NULL)
            *published_generation = copy.generation;
        result = 0;
    } else {
        result = FR_GALLERY_ERR_STALE;
    }
    (void)pthread_mutex_unlock(&control->gallery_publish_mutex);
done:
    (void)pthread_mutex_unlock(&control->gallery_writer_mutex);
    return result;
}

static int mutate(struct fr_control *control, struct parsed_command *command,
                  char *out, size_t size)
{
    enum gallery_mutation mutation;
    struct fr_gallery current;
    uint32_t id, generation = 0U, published;
    const char *generation_token;
    const char *alias = NULL;
    int changed;

    if (!fr_strcmp(command->word[0], "RENAME")) {
        if (command->count != 4U || !fr_gallery_alias_valid(command->word[2]))
            return respond(out, size, "ERR ARGS\n");
        mutation = GALLERY_RENAME;
        alias = command->word[2];
        generation_token = command->word[3];
    } else {
        if (command->count != 3U)
            return respond(out, size, "ERR ARGS\n");
        generation_token = command->word[2];
        if (!fr_strcmp(command->word[0], "ENABLE"))
            mutation = GALLERY_ENABLE;
        else if (!fr_strcmp(command->word[0], "DISABLE"))
            mutation = GALLERY_DISABLE;
        else
            mutation = GALLERY_DELETE;
    }
    if (decimal_u32(command->word[1], 0, &id) < 0 ||
        parse_generation(generation_token, out, size, &generation) < 0)
        return respond(out, size, "ERR ARGS\n");

    changed = gallery_transaction(control, mutation, generation, id, alias,
                                  NULL, &published);
    if (changed == FR_GALLERY_ERR_STALE) {
        if (fr_control_gallery_snapshot(control, &current) < 0)
            return respond(out, size, "ERR INTERNAL\n");
        return respond(out, size, "ERR STALE_GALLERY generation=%u\n",
                       current.generation);
    }
    if (changed == GALLERY_TRANSACTION_INVALID)
        return respond(out, size, "ERR NOT_FOUND_OR_INVALID\n");
    if (changed == FR_GALLERY_ERR_UNCERTAIN)
        return respond(out, size, "ERR SAVE_UNCERTAIN\n");
    if (changed == GALLERY_TRANSACTION_READ_ONLY)
        return respond(out, size, "ERR READ_ONLY\n");
    if (changed < 0)
        return respond(out, size, "ERR SAVE_FAILED\n");
    return respond(out, size, "OK UPDATED generation=%u\n", published);
}

static int photo_import(struct fr_control *control,
                        struct parsed_command *command,
                        char *out, size_t size)
{
    struct fr_gallery gallery;
    struct enroll_commit commit;
    uint32_t id, generation = 0U, published;
    char reason[32] = "FAILED";
    int changed;

    if (command->count != 4U ||
        decimal_u32(command->word[1], 0, &id) < 0 ||
        !fr_gallery_alias_valid(command->word[2]) ||
        parse_generation(command->word[3], out, size, &generation) < 0)
        return respond(out, size, "ERR ARGS\n");
    if (fr_control_gallery_snapshot(control, &gallery) < 0)
        return respond(out, size, "ERR INTERNAL\n");
    changed = require_snapshot_generation(&gallery, generation, out, size);
    if (changed < 0)
        return changed;
    if (fr_gallery_find(&gallery, id) != NULL)
        return respond(out, size, "ERR PERSON_EXISTS\n");
    if (control->photo_import_fn == NULL)
        return respond(out, size, "ERR PHOTO_UNAVAILABLE\n");

    memset(&commit, 0, sizeof(commit));
    commit.person_id = id;
    FR_COPY(commit.alias, command->word[2]);
    commit.sample_count = FR_ENROLL_MAX_SAMPLES;
    for (size_t frame = 0U; frame < commit.sample_count; ++frame) {
        if (control->photo_import_fn(control->photo_import_opaque, frame,
                                     commit.samples[frame], reason) < 0)
            return respond(out, size, "ERR PHOTO_FRAME_%zu_%s\n",
                           frame + 1U, reason);
    }
    changed = gallery_transaction(control, GALLERY_ENROLL, generation, id,
                                  commit.alias, &commit, &published);
    if (changed == FR_GALLERY_ERR_STALE)
        return respond(out, size, "ERR STALE_GALLERY\n");
    if (changed == GALLERY_TRANSACTION_INVALID)
        return respond(out, size, "ERR NOT_FOUND_OR_INVALID\n");
    if (changed == FR_GALLERY_ERR_UNCERTAIN)
        return respond(out, size, "ERR SAVE_UNCERTAIN\n");
    if (changed == GALLERY_TRANSACTION_READ_ONLY)
        return respond(out, size, "ERR READ_ONLY\n");
    if (changed < 0)
        return respond(out, size, "ERR SAVE_FAILED\n");
    return respond(out, size,
                   "OK PHOTO_IMPORTED generation=%u samples=%zu\n", published,
                   commit.sample_count);
}

int fr_control_command(struct fr_control *control, const char *line,
                       char *out, size_t size)
{
    struct parsed_command command;
    if (out == NULL || size == 0U) return -1;
    if (control == NULL || control->gallery == NULL || !control->initialized ||
        parse_command(line, &command) < 0)
        return respond(out,size,"ERR PROTOCOL\n");
    if (!fr_strcmp(command.word[0],"STATUS"))
        return command.count==1U?status_command(control,out,size):respond(out,size,"ERR ARGS\n");
    if (!fr_strcmp(command.word[0],"LIST"))
        return command.count==1U?list_command(control,out,size):respond(out,size,"ERR ARGS\n");
    if (!fr_strcmp(command.word[0],"SNAPSHOT"))
        return command.count==2U&&!fr_strcmp(command.word[1],"EXPORT")?snapshot_command(control,out,size):respond(out,size,"ERR ARGS\n");
    if (!fr_strcmp(command.word[0],"ENROLL_BEGIN")) return enroll_begin(control,&command,out,size);
    if (!fr_strcmp(command.word[0],"ENROLL_STATUS"))
        return command.count==1U?enroll_status(control,out,size):respond(out,size,"ERR ARGS\n");
    if (!fr_strcmp(command.word[0],"ENROLL_CANCEL")) return enroll_cancel(control,&command,out,size);
    if (!fr_strcmp(command.word[0],"PHOTO_IMPORT")) return photo_import(control,&command,out,size);
    if (!fr_strcmp(command.word[0],"RENAME") || !fr_strcmp(command.word[0],"ENABLE") ||
        !fr_strcmp(command.word[0],"DISABLE") || !fr_strcmp(command.word[0],"DELETE"))
        return mutate(control,&command,out,size);
    return respond(out,size,"ERR UNKNOWN\n");
}

/* Caller holds enroll_mutex and the phase is COLLECTING. The timeout runs
 * from the first frame seen after ENROLL_BEGIN. Returns 1 after timing out. */
static int enroll_timed_out_locked(struct fr_control *control, uint64_t now)
{
    if (control->enroll.started_ms == 0U)
        control->enroll.started_ms = now;
    if (now - control->enroll.started_ms <= FR_ENROLL_TIMEOUT_MS)
        return 0;
    ++control->enroll.epoch;
    control->enroll.phase = FR_ENROLL_IDLE;
    control->enroll.accepted = 0U;
    control->enroll.target_samples = 0U;
    FR_COPY(control->enroll.reason, "TIMEOUT");
    return 1;
}

int fr_control_enroll_reject(struct fr_control *control, const char *reason,
                             uint64_t now)
{
    int result = 0;

    if (control == NULL || reason == NULL || !control->initialized)
        return -1;
    if (pthread_mutex_lock(&control->enroll_mutex) != 0)
        return -1;
    if (control->enroll.phase != FR_ENROLL_COLLECTING ||
        enroll_timed_out_locked(control, now))
        result = -1;
    else
        FR_COPY(control->enroll.reason, reason);
    (void)pthread_mutex_unlock(&control->enroll_mutex);
    return result;
}

static int enroll_embedding_valid(const struct fr_control *control,
                                  const float *embedding, float score)
{
    size_t i;
    double norm = 0.0;

    if (control == NULL || embedding == NULL || !isfinite(score) ||
        !control->initialized)
        return 0;
    for (i = 0U; i < FR_GALLERY_EMBEDDING_SIZE; ++i) {
        if (!isfinite(embedding[i]))
            return 0;
        norm += (double)embedding[i] * embedding[i];
    }
    return norm >= 0.99 && norm <= 1.01;
}

/* Per-frame enrolment gate: the reject reason, or NULL to accept. Caller holds enroll_mutex. */
static const char *enroll_reject_reason_locked(const struct fr_control *control,
                                               size_t faces, float score,
                                               float width, float height,
                                               int frontal, float sharpness,
                                               uint64_t now)
{
    if (faces != 1U)
        return faces == 0U ? "NO_FACE" : "MULTIPLE_FACES";
    if (score < 0.8f)
        return "LOW_SCORE";
    if (width < 96.0f || height < 96.0f)
        return "FACE_TOO_SMALL";
    if (!frontal)
        return "NOT_FRONTAL";
    if (sharpness <= 0.0f)
        return "LOW_SHARPNESS";
    if (control->enroll.accepted > 0U &&
        now - control->enroll.last_sample_ms < FR_ENROLL_INTERVAL_MS)
        return "WAIT_INTERVAL";
    return NULL;
}

int fr_control_enroll_observe(struct fr_control *control, const float *embedding,
                              size_t faces, float score, float width, float height,
                              int frontal, float sharpness, uint64_t now)
{
    struct enroll_commit commit;
    uint64_t epoch;
    uint32_t base_generation;
    size_t i;
    double similarity = 0.0;
    int transaction_result;
    const char *reject;

    if (!enroll_embedding_valid(control, embedding, score))
        return -1;

    if (pthread_mutex_lock(&control->enroll_mutex) != 0)
        return -1;
    if (control->enroll.phase != FR_ENROLL_COLLECTING) {
        (void)pthread_mutex_unlock(&control->enroll_mutex);
        return -1;
    }
    if (enroll_timed_out_locked(control, now)) {
        (void)pthread_mutex_unlock(&control->enroll_mutex);
        return -1;
    }
    reject = enroll_reject_reason_locked(control, faces, score, width, height,
                                         frontal, sharpness, now);
    if (reject != NULL) {
        FR_COPY(control->enroll.reason, reject);
        (void)pthread_mutex_unlock(&control->enroll_mutex);
        return 0;
    }
    if (control->enroll.accepted > 0U) {
        for (i = 0U; i < FR_GALLERY_EMBEDDING_SIZE; ++i)
            similarity += (double)embedding[i] * control->enroll.samples[0][i];
        if (similarity < 0.80) {
            FR_COPY(control->enroll.reason, "IDENTITY_MISMATCH");
            (void)pthread_mutex_unlock(&control->enroll_mutex);
            return -1;
        }
    }

    memcpy(control->enroll.samples[control->enroll.accepted], embedding,
           sizeof(control->enroll.samples[0]));
    control->enroll.last_sample_ms = now;
    ++control->enroll.accepted;
    snprintf(control->enroll.reason, sizeof(control->enroll.reason),
             "ACCEPTED_%zu", control->enroll.accepted);
    if (control->enroll.accepted < control->enroll.target_samples) {
        (void)pthread_mutex_unlock(&control->enroll_mutex);
        return 0;
    }

    memset(&commit, 0, sizeof(commit));
    commit.person_id = control->enroll.person_id;
    FR_COPY(commit.alias, control->enroll.alias);
    commit.sample_count = control->enroll.target_samples;
    memcpy(commit.samples, control->enroll.samples, sizeof(commit.samples));
    epoch = control->enroll.epoch;
    base_generation = control->enroll.base_generation;
    control->enroll.phase = FR_ENROLL_COMMITTING;
    FR_COPY(control->enroll.reason, "COMMITTING");
    (void)pthread_mutex_unlock(&control->enroll_mutex);

    transaction_result = gallery_transaction(control, GALLERY_ENROLL,
        base_generation, commit.person_id, commit.alias, &commit, NULL);

    if (pthread_mutex_lock(&control->enroll_mutex) != 0)
        return -1;
    if (control->enroll.epoch == epoch &&
        control->enroll.phase == FR_ENROLL_COMMITTING) {
        control->enroll.phase = FR_ENROLL_IDLE;
        control->enroll.accepted = 0U;
        control->enroll.target_samples = 0U;
        FR_COPY(control->enroll.reason,
                transaction_result == 0 ? "COMMITTED" :
                transaction_result == FR_GALLERY_ERR_STALE ? "STALE_GALLERY" :
                transaction_result == FR_GALLERY_ERR_UNCERTAIN ? "SAVE_UNCERTAIN" :
                transaction_result == GALLERY_TRANSACTION_READ_ONLY ? "READ_ONLY" :
                "SAVE_FAILED");
    }
    (void)pthread_mutex_unlock(&control->enroll_mutex);
    return transaction_result == 0 ? 0 : -1;
}

static int write_all(int fd, const char *data, size_t size)
{
    while(size>0U) { ssize_t sent=write(fd,data,size); if(sent<0&&errno==EINTR) continue; if(sent<=0) return -1; data+=sent; size-=(size_t)sent; }
    return 0;
}

static void serve_client(struct fr_control *control, int client)
{
    char line[FR_CONTROL_LINE_MAX+2U];
    char response[RESPONSE_MAX];
    size_t used=0U;
    int complete=0, invalid=0;
    while(!complete) {
        uint8_t byte;
        ssize_t got=read(client,&byte,1U);
        if(got<0&&errno==EINTR) continue;
        if(got<=0) break;
        if(byte==0U) invalid=1;
        if(used<sizeof(line)-1U) line[used++]=(char)byte; else invalid=1;
        if(byte=='\n') complete=1;
    }
    if(invalid || !complete || used>FR_CONTROL_LINE_MAX) {
        respond(response,sizeof(response),"ERR PROTOCOL\n");
    } else { line[used]='\0'; (void)fr_control_command(control,line,response,sizeof(response)); }
    (void)write_all(client,response,strlen(response));
}

int fr_control_serve(struct fr_control *control, const char *path,
                     atomic_bool *running)
{
    int server=-1, result=-1;
    struct sockaddr_un address;
    mode_t old_mask;
    if(control==NULL||path==NULL||running==NULL||strlen(path)>=sizeof(address.sun_path)) return -1;
    server=socket(AF_UNIX,SOCK_STREAM,0); if(server<0) return -1;
    memset(&address,0,sizeof(address)); address.sun_family=AF_UNIX; FR_COPY(address.sun_path, path);
    old_mask=umask(077); unlink(path);
    if(bind(server,(struct sockaddr *)&address,sizeof(address))<0 || chmod(path,0600)<0 || listen(server,4)<0) goto done;
    umask(old_mask); old_mask=(mode_t)-1; result=0;
    while (atomic_load(running)) {
        struct pollfd wait_fd={server,POLLIN,0};
        int ready=poll(&wait_fd,1,100);
        if(ready<0) { if(errno==EINTR) continue; result=-1; break; }
        if(ready==0) continue;
        if(wait_fd.revents&POLLIN) {
            int client=accept(server,NULL,NULL);
            struct timeval timeout={IO_TIMEOUT_SECONDS,0};
            if(client<0) { if(errno==EINTR) continue; result=-1; break; }
            (void)setsockopt(client,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout));
            (void)setsockopt(client,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof(timeout));
            serve_client(control,client); close(client);
        }
    }
done:
    if (old_mask != (mode_t)-1)
        umask(old_mask);
    if (server >= 0)
        close(server);
    unlink(path);
    return result;
}
