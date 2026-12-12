/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef AIC_PAGETYPES_H
#define AIC_PAGETYPES_H

enum PageId {
    PageHome = 0,
    PageArtVg,
    PageVideo,
    PageGallery,
    PageTouch,
    PageWifi,
    PageSystem,
    /* Not on the navigation rail; the home page card opens it. */
    PageSettings,
    PageCount,
};

#endif // AIC_PAGETYPES_H
