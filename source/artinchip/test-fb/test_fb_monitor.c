// SPDX-License-Identifier: Apache-2.0
/*
 * Copyright (C) 2020-2026 ArtinChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#include <linux/fb.h>
#include <artinchip/sample_base.h>
#include <signal.h>
#include <termios.h>

#include "test_fb_monitor.h"

/* Time each pattern stays on screen during the auto-cycle. */
#define MONITOR_HOLD_MS		3000

/* Number of steps used by the saturation / contrast patterns. */
#define MONITOR_STEPS		11

static volatile sig_atomic_t g_monitor_stop;
static volatile sig_atomic_t g_monitor_paused;
static struct termios g_saved_tio;
static int g_monitor_tty;

static void monitor_sigint(int sig)
{
	(void)sig;
	g_monitor_stop = 1;
}

/*
 * Put stdin into non-canonical (raw) mode so a single Space press is seen
 * immediately. Only takes effect when stdin is an interactive terminal; the
 * old termios is saved so it can be restored afterwards.
 */
static void monitor_terminal_raw(int enable)
{
	struct termios tio;

	if (enable) {
		if (!isatty(STDIN_FILENO))
			return;
		if (tcgetattr(STDIN_FILENO, &g_saved_tio) != 0)
			return;
		tio = g_saved_tio;
		tio.c_lflag &= ~(ICANON | ECHO);
		tio.c_cc[VMIN] = 0;	/* non-blocking read */
		tio.c_cc[VTIME] = 0;
		if (tcsetattr(STDIN_FILENO, TCSANOW, &tio) == 0)
			g_monitor_tty = 1;
	} else if (g_monitor_tty) {
		tcsetattr(STDIN_FILENO, TCSANOW, &g_saved_tio);
		g_monitor_tty = 0;
	}
}

/* Drain pending stdin input; return 1 if a Space was seen this call. */
static int monitor_space_pressed(void)
{
	unsigned char buf[32];
	int hit = 0;
	ssize_t n;
	int i;

	if (!g_monitor_tty)
		return 0;

	while ((n = read(STDIN_FILENO, buf, sizeof(buf))) > 0) {
		for (i = 0; i < (int)n; i++)
			if (buf[i] == ' ')
				hit = 1;
	}

	return hit;
}

/*
 * Hold for ms milliseconds in small slices so Space can toggle pause.
 * While paused the countdown is frozen (the current pattern stays on screen)
 * until Space resumes it; Ctrl-C (g_monitor_stop) breaks out immediately.
 */
static void monitor_wait(int ms)
{
	const int slice = 50;
	int elapsed = 0;

	while (elapsed < ms && !g_monitor_stop) {
		if (monitor_space_pressed()) {
			g_monitor_paused = !g_monitor_paused;
			printf("\r   [%s]          \n",
			       g_monitor_paused ? "PAUSED" : "RUNNING");
			fflush(stdout);
		}

		if (g_monitor_paused) {
			usleep(slice * 1000);
			continue;
		}

		usleep(slice * 1000);
		elapsed += slice;
	}
}

/* Cached framebuffer state shared by every pattern. */
struct fb_ctx {
	struct fb_var_screeninfo var;
	struct fb_fix_screeninfo fix;
	unsigned char *map;
	int width;
	int height;
	int bytes;	/* bytes per pixel */
	int pitch;	/* bytes per line */
};

/*
 * Pack an 8-bit RGB triple into the framebuffer's native pixel layout by
 * honoring each color field's offset/length, so RGB565 / RGB888 / XRGB8888
 * (and ARGB8888) are all handled without hardcoding byte order.
 */
static u32 fb_pack_pixel(struct fb_ctx *c, u8 r, u8 g, u8 b)
{
	const struct fb_bitfield *red = &c->var.red;
	const struct fb_bitfield *green = &c->var.green;
	const struct fb_bitfield *blue = &c->var.blue;
	const struct fb_bitfield *transp = &c->var.transp;
	u32 pixel = 0;

	if (red->length && red->length <= 8)
		pixel |= (u32)(r >> (8 - red->length)) << red->offset;
	if (green->length && green->length <= 8)
		pixel |= (u32)(g >> (8 - green->length)) << green->offset;
	if (blue->length && blue->length <= 8)
		pixel |= (u32)(b >> (8 - blue->length)) << blue->offset;

	if (transp->length)
		pixel |= ((1U << transp->length) - 1) << transp->offset;
	else if (c->bytes == 4)
		pixel |= 0xFFU << 24;	/* XRGB8888: keep pixel opaque */

	return pixel;
}

static void fb_put_pixel(struct fb_ctx *c, int x, int y, u8 r, u8 g, u8 b)
{
	u32 pixel = fb_pack_pixel(c, r, g, b);
	unsigned char *dst = c->map + (size_t)y * c->pitch + (size_t)x * c->bytes;

	memcpy(dst, &pixel, c->bytes);
}

static void fb_fill(struct fb_ctx *c, u8 r, u8 g, u8 b)
{
	int x, y;

	for (y = 0; y < c->height; y++)
		for (x = 0; x < c->width; x++)
			fb_put_pixel(c, x, y, r, g, b);
}

/* Paint one full-height column at x with a solid color. */
static void fb_fill_column(struct fb_ctx *c, int x, u8 r, u8 g, u8 b)
{
	int y;

	for (y = 0; y < c->height; y++)
		fb_put_pixel(c, x, y, r, g, b);
}

/* Integer HSV -> RGB, h in [0, 360), s/v in [0, 255]. No libm dependency. */
static void hsv_to_rgb(int h, int s, int v, u8 *r, u8 *g, u8 *b)
{
	int region, f, p, q, t;

	if (s == 0) {
		*r = *g = *b = v;
		return;
	}

	region = h / 60;
	f = (h - region * 60) * 255 / 60;
	p = v * (255 - s) / 255;
	q = v * (255 - s * f / 255) / 255;
	t = v * (255 - s * (255 - f) / 255) / 255;

	switch (region) {
	case 0: *r = v; *g = t; *b = p; break;
	case 1: *r = q; *g = v; *b = p; break;
	case 2: *r = p; *g = v; *b = t; break;
	case 3: *r = p; *g = q; *b = v; break;
	case 4: *r = t; *g = p; *b = v; break;
	default: *r = v; *g = p; *b = q; break;	/* region == 5 */
	}
}

static void draw_solid_red(struct fb_ctx *c)
{
	fb_fill(c, 0xFF, 0x00, 0x00);
}

static void draw_solid_green(struct fb_ctx *c)
{
	fb_fill(c, 0x00, 0xFF, 0x00);
}

static void draw_solid_blue(struct fb_ctx *c)
{
	fb_fill(c, 0x00, 0x00, 0xFF);
}

static void draw_solid_black(struct fb_ctx *c)
{
	fb_fill(c, 0x00, 0x00, 0x00);
}

static void draw_solid_white(struct fb_ctx *c)
{
	fb_fill(c, 0xFF, 0xFF, 0xFF);
}

/* Horizontal ramp on a single channel: full-scale at left -> black at right. */
static void draw_channel_gradient(struct fb_ctx *c, int channel)
{
	int denom = c->width > 1 ? c->width - 1 : 1;
	int x, y;

	for (x = 0; x < c->width; x++) {
		u8 val = (u8)((long)(denom - x) * 255 / denom);
		u8 r = channel == 0 ? val : 0;
		u8 g = channel == 1 ? val : 0;
		u8 b = channel == 2 ? val : 0;

		for (y = 0; y < c->height; y++)
			fb_put_pixel(c, x, y, r, g, b);
	}
}

static void draw_red_gradient(struct fb_ctx *c)
{
	draw_channel_gradient(c, 0);
}

static void draw_green_gradient(struct fb_ctx *c)
{
	draw_channel_gradient(c, 1);
}

static void draw_blue_gradient(struct fb_ctx *c)
{
	draw_channel_gradient(c, 2);
}

static void draw_checkerboard(struct fb_ctx *c)
{
	int blk = c->width / 16;
	int x, y;

	if (blk < 8)
		blk = 8;

	for (y = 0; y < c->height; y++) {
		for (x = 0; x < c->width; x++) {
			int on = ((x / blk) + (y / blk)) & 1;
			u8 v = on ? 0xFF : 0x00;

			fb_put_pixel(c, x, y, v, v, v);
		}
	}
}

/* Gray grid for linearity, with red/green center cross for convergence. */
static void draw_grid(struct fb_ctx *c)
{
	int step = c->width / 24;
	int cx = c->width / 2;
	int cy = c->height / 2;
	int x, y;

	if (step < 8)
		step = 8;

	for (y = 0; y < c->height; y++) {
		for (x = 0; x < c->width; x++) {
			u8 r = 0, g = 0, b = 0;

			if (x == cx)
				r = 0xFF;
			else if (y == cy)
				g = 0xFF;
			else if (x % step < 2 || y % step < 2)
				r = g = b = 180;

			fb_put_pixel(c, x, y, r, g, b);
		}
	}
}

/* Smooth full-hue sweep at max saturation/value (common "color" test bar):
 * magenta -> red -> yellow -> green -> cyan -> blue -> magenta.
 */
static void draw_saturation(struct fb_ctx *c)
{
	int denom = c->width > 1 ? c->width - 1 : 1;
	int x;

	for (x = 0; x < c->width; x++) {
		int h = (300 + (int)((long)x * 360 / denom)) % 360;
		u8 r, g, b;

		hsv_to_rgb(h, 0xFF, 0xFF, &r, &g, &b);
		fb_fill_column(c, x, r, g, b);
	}
}

/* Vertical grayscale bars from black to white for contrast / black level. */
static void draw_contrast(struct fb_ctx *c)
{
	int denom = MONITOR_STEPS - 1;
	int x, i;

	for (x = 0; x < c->width; x++) {
		int v;

		i = (int)((long)x * denom / c->width);
		if (i > denom)
			i = denom;
		v = i * 255 / denom;

		fb_fill_column(c, x, v, v, v);
	}
}

struct monitor_pattern {
	const char *name;
	void (*draw)(struct fb_ctx *c);
};

static const struct monitor_pattern g_patterns[] = {
	{ "Solid Red",             draw_solid_red },
	{ "Solid Green",           draw_solid_green },
	{ "Solid Blue",            draw_solid_blue },
	{ "Solid Black",           draw_solid_black },
	{ "Solid White",           draw_solid_white },
	{ "Red Gradient",          draw_red_gradient },
	{ "Green Gradient",        draw_green_gradient },
	{ "Blue Gradient",         draw_blue_gradient },
	{ "Checkerboard",          draw_checkerboard },
	{ "Grid + Center Lines",   draw_grid },
	{ "Saturation Sweep",      draw_saturation },
	{ "Contrast (Gray Steps)", draw_contrast },
};

static int fb_ctx_init(struct fb_ctx *c, int fd)
{
	if (ioctl(fd, FBIOGET_FSCREENINFO, &c->fix) < 0) {
		ERR("ioctl FBIOGET_FSCREENINFO\n");
		return -1;
	}
	if (ioctl(fd, FBIOGET_VSCREENINFO, &c->var) < 0) {
		ERR("ioctl FBIOGET_VSCREENINFO\n");
		return -1;
	}

	c->width  = (int)c->var.xres;
	c->height = (int)c->var.yres;
	c->bytes  = ((int)c->var.bits_per_pixel + 7) / 8;
	c->pitch  = c->fix.line_length ? (int)c->fix.line_length
				       : c->width * c->bytes;

	if (c->width <= 0 || c->height <= 0 ||
	    (c->bytes != 2 && c->bytes != 3 && c->bytes != 4)) {
		ERR("Unsupported framebuffer: %dx%d, %d bpp\n",
		    c->width, c->height, (int)c->var.bits_per_pixel);
		return -1;
	}

	c->map = mmap(NULL, c->fix.smem_len, PROT_READ | PROT_WRITE,
		      MAP_SHARED, fd, 0);
	if (c->map == MAP_FAILED) {
		ERR("mmap framebuffer\n");
		return -1;
	}

	return 0;
}

int fb_monitor_test(int fd)
{
	struct fb_ctx c;
	size_t count = ARRAY_SIZE(g_patterns);
	size_t i;

	if (fb_ctx_init(&c, fd) < 0)
		return -1;

	printf("Monitor test: %zu patterns, %d ms each, %dx%d @ %dbpp\n",
	       count, MONITOR_HOLD_MS, c.width, c.height,
	       (int)c.var.bits_per_pixel);
	printf("Press Space to pause/resume, Ctrl-C to exit.\n");
	fflush(stdout);

	g_monitor_stop = 0;
	g_monitor_paused = 0;
	signal(SIGINT, monitor_sigint);
	monitor_terminal_raw(1);

	for (i = 0; i < count && !g_monitor_stop; i++) {
		g_patterns[i].draw(&c);
		printf("[%zu/%zu] %s\n", i + 1, count, g_patterns[i].name);
		fflush(stdout);

		monitor_wait(MONITOR_HOLD_MS);
	}

	monitor_terminal_raw(0);
	signal(SIGINT, SIG_DFL);
	printf("\nMonitor test exit.\n");

	munmap(c.map, c.fix.smem_len);
	return 0;
}
