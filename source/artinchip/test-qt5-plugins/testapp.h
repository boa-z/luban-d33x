/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef TESTAPP_H
#define TESTAPP_H

// Where the test assets are installed, and the switches that change what
// the test does at run time. Shared by the pages and by main().

static const char *kImageDir = "/usr/share/test-qt5-plugins/images/";
static const char *kFontDir = "/usr/share/test-qt5-plugins/fonts";
// The six cube textures are named cube_*.png in the shared image
// directory; they belong to the cube page, not to the slide show.
static const char *kCubeFacePrefix = "cube_";

#define TEST_QT5_PLUGINS_DEBUG 0
// Enable the ImageCache (decoded images kept by path, bounded by a
// byte limit). Set to 0 to decode on every image switch — a
// decode-path stress test for the aicimage (MPP hardware) plugin.
#define TEST_QT5_PLUGINS_IMAGE_CACHE 1

static bool verbose_debug()
{
#if TEST_QT5_PLUGINS_DEBUG
    return true;
#else
    return false;
#endif
}

#endif // TESTAPP_H
