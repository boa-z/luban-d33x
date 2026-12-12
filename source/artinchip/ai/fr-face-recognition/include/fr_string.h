// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#ifndef FR_STRING_H
#define FR_STRING_H

#include <stddef.h>

static inline void fr_copy(char *destination, size_t capacity,
                           const char *source)
{
    size_t i;

    for (i = 0U; i + 1U < capacity && source[i] != '\0'; ++i)
        destination[i] = source[i];
    if (capacity > 0U)
        destination[i] = '\0';
}

#define FR_COPY(destination, source) \
    fr_copy((destination), sizeof(destination), (source))

static inline int fr_strcmp(const char *left, const char *right)
{
    const unsigned char *a = (const unsigned char *)left;
    const unsigned char *b = (const unsigned char *)right;

    while (*a != '\0' && *a == *b) {
        ++a;
        ++b;
    }
    return (int)*a - (int)*b;
}

#endif
