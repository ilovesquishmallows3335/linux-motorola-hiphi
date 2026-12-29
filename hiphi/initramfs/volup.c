// SPDX-License-Identifier: MIT
/* Exits with 0 if Volume Up is being held on any input device. */
#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <unistd.h>

int main(void)
{
	for (int i = 0; i < 16; i++) {
		unsigned char keys[KEY_MAX / 8 + 1] = { 0 };
		char path[32];
		int fd, held;

		snprintf(path, sizeof(path), "/dev/input/event%d", i);
		fd = open(path, O_RDONLY);
		if (fd < 0)
			continue;
		held = ioctl(fd, EVIOCGKEY(sizeof(keys)), keys) >= 0 &&
		       (keys[KEY_VOLUMEUP / 8] >> (KEY_VOLUMEUP % 8) & 1);
		close(fd);
		if (held)
			return 0;
	}
	return 1;
}
