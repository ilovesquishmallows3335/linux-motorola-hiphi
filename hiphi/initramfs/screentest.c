// SPDX-License-Identifier: MIT
/*
 * Shows a test pattern on /dev/fb0 and draws wherever the screen is touched.
 * The pattern makes compression faults visible: solid colours, a gradient,
 * fine lines and a one pixel border.
 */
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define SLOTS 10

static int fb;
static struct fb_var_screeninfo var;
static struct fb_fix_screeninfo fix;

static uint32_t pattern(int x, int y)
{
	static const uint32_t bars[] = {
		0xffffff, 0xffff00, 0x00ffff, 0x00ff00,
		0xff00ff, 0xff0000, 0x0000ff, 0x000000,
	};
	int w = var.xres, h = var.yres;

	if (!x || !y || x == w - 1 || y == h - 1)
		return 0xffffff;
	if (y < h / 4)
		return bars[x * 8 / w];
	if (y < h / 4 + 200)
		return (x * 255 / w) * 0x010101;
	if (y < h / 4 + 400)
		return x & 1 ? 0xffffff : 0;
	return 0x101840;
}

static void box(int cx, int cy, int r, uint32_t color)
{
	uint32_t row[256];
	int x0 = cx - r, x1 = cx + r, y;

	if (x0 < 0)
		x0 = 0;
	if (x1 > (int)var.xres)
		x1 = var.xres;
	if (x1 <= x0 || x1 - x0 > 256)
		return;
	for (int i = 0; i < x1 - x0; i++)
		row[i] = color;
	for (y = cy - r; y < cy + r; y++)
		if (y >= 0 && y < (int)var.yres &&
		    pwrite(fb, row, (x1 - x0) * 4,
			   (off_t)y * fix.line_length + x0 * 4) < 0)
			perror("fb write");
}

int main(int argc, char **argv)
{
	static const uint32_t finger[SLOTS] = {
		0xff4040, 0x40ff40, 0x4080ff, 0xffff40, 0xff40ff,
		0x40ffff, 0xffffff, 0xff9020, 0x9040ff, 0x90ff90,
	};
	struct input_absinfo ax, ay;
	int px[SLOTS], py[SLOTS], down[SLOTS] = { 0 }, slot = 0, ts = -1;
	unsigned long touches = 0;
	uint32_t *line;

	fb = open("/dev/fb0", O_RDWR);
	if (fb < 0 || ioctl(fb, FBIOGET_VSCREENINFO, &var) ||
	    ioctl(fb, FBIOGET_FSCREENINFO, &fix)) {
		perror("No screen: /dev/fb0");
		return 1;
	}
	printf("Screen: %ux%u, %u bpp\n", var.xres, var.yres, var.bits_per_pixel);
	if (var.bits_per_pixel != 32)
		return 1;

	line = malloc(var.xres * 4);
	if (!line)
		return 1;
	for (unsigned int y = 0; y < var.yres; y++) {
		for (unsigned int x = 0; x < var.xres; x++)
			line[x] = pattern(x, y);
		if (pwrite(fb, line, var.xres * 4, (off_t)y * fix.line_length) < 0) {
			perror("fb write");
			return 1;
		}
	}
	printf("Pattern drawn.\n");
	if (argc > 1 && argv[1][0] == '-' && argv[1][1] == 'p')
		return 0;

	for (int i = 0; i < 16 && ts < 0; i++) {
		char path[32];

		snprintf(path, sizeof(path), "/dev/input/event%d", i);
		ts = open(path, O_RDONLY);
		if (ts >= 0 && (ioctl(ts, EVIOCGABS(ABS_MT_POSITION_X), &ax) ||
				ioctl(ts, EVIOCGABS(ABS_MT_POSITION_Y), &ay) ||
				ax.maximum <= 0 || ay.maximum <= 0)) {
			close(ts);
			ts = -1;
		}
	}
	if (ts < 0) {
		printf("No touchscreen found.\n");
		return 1;
	}
	printf("Touchscreen: %dx%d. Draw on it; Ctrl+C stops.\n",
	       ax.maximum, ay.maximum);

	for (int i = 0; i < SLOTS; i++)
		px[i] = py[i] = -1;
	for (;;) {
		struct input_event ev;

		if (read(ts, &ev, sizeof(ev)) != sizeof(ev))
			return 1;
		if (ev.type == EV_ABS && ev.code == ABS_MT_SLOT) {
			slot = ev.value;
		} else if (slot < 0 || slot >= SLOTS) {
			continue;
		} else if (ev.type == EV_ABS && ev.code == ABS_MT_TRACKING_ID) {
			down[slot] = ev.value >= 0;
			touches += down[slot];
		} else if (ev.type == EV_ABS && ev.code == ABS_MT_POSITION_X) {
			px[slot] = (int64_t)ev.value * var.xres / ax.maximum;
		} else if (ev.type == EV_ABS && ev.code == ABS_MT_POSITION_Y) {
			py[slot] = (int64_t)ev.value * var.yres / ay.maximum;
		} else if (ev.type == EV_SYN && ev.code == SYN_REPORT) {
			for (int i = 0; i < SLOTS; i++)
				if (down[i] && px[i] >= 0 && py[i] >= 0)
					box(px[i], py[i], 20, finger[i]);
			printf("\rtouches %lu, last at %d,%d   ", touches,
			       px[slot], py[slot]);
			fflush(stdout);
		}
	}
}
