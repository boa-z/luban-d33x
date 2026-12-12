/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef QDISPLAYDEBUG_H
#define QDISPLAYDEBUG_H

/* Set to 1 to enable verbose debug output */
#define QDISPLAY_DEBUG_ENABLE 0

#if QDISPLAY_DEBUG_ENABLE
#include <QDebug>
#define qdisplay_debug qDebug
#else
#define qdisplay_debug(fmt, ...) ((void)0)
#endif

#endif // QDISPLAYDEBUG_H
