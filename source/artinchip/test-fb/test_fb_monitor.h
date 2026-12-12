/* SPDX-License-Identifier: Apache-2.0
 *
 * Copyright (C) 2020-2026 ArtinChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 *
 * Monitor test mode for test_fb: cycle through professional display
 * test patterns (solid colors, gradients, checkerboard, grid, saturation,
 * contrast) on the framebuffer. Kept in a separate translation unit so the
 * core test_fb.c stays untouched apart from a single entry call.
 */

#ifndef _TEST_FB_MONITOR_H_
#define _TEST_FB_MONITOR_H_

/*
 * Run the monitor test patterns on the framebuffer already opened as fd.
 * It maps the buffer, then shows every pattern once (each for a fixed hold
 * time) before returning. During the run Space pauses/resumes the cycle and
 * Ctrl-C aborts it early. Returns 0 on normal exit, or a negative value on
 * setup failure.
 */
int fb_monitor_test(int fd);

#endif /* _TEST_FB_MONITOR_H_ */
