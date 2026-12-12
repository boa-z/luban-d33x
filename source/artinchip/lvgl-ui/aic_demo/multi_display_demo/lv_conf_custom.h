/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef LV_CONF_CUSTOM_H
#define LV_CONF_CUSTOM_H

/* The demo uses ArtVG vector drawing and built-in fonts only.  FreeType is
 * not linked unless the package enables it. */
#undef LV_USE_FREETYPE
#define LV_USE_FREETYPE 0

#endif /* LV_CONF_CUSTOM_H */
