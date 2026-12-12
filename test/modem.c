/*
 * Copyright (C) 2026 Ivan Gaydardzhiev
 * SPDX-License-Identifier: GPL-3.0-only
 */

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <termios.h>

static int fd;

static void
say(const char *s)
{
	if (write(fd, s, strlen(s)) < 0)
		exit(1);
}

int
main(int argc, char **argv)
{
	char b[1024], c;
	size_t n = 0;
	int text = 0, fail = argc > 2 && !strcmp(argv[2], "fail"), hold;
	struct termios t;

	fd = posix_openpt(O_RDWR | O_NOCTTY);
	if (argc < 2 || fd < 0 || grantpt(fd) || unlockpt(fd))
		return 1;
	unlink(argv[1]);
	if (symlink(ptsname(fd), argv[1]))
		return 1;
	hold = open(ptsname(fd), O_RDWR | O_NOCTTY);
	if (hold < 0 || tcgetattr(hold, &t))
		return 1;
	cfmakeraw(&t);
	tcsetattr(hold, TCSANOW, &t);
	while (read(fd, &c, 1) == 1) {
		if (c == 27) {
			n = 0;
			text = 0;
			continue;
		}
		if (write(fd, &c, 1) != 1)
			return 1;
		if (text && c == 26) {
			b[n] = 0;
			printf("text %s\n", b);
			fflush(stdout);
			say(fail ? "\r\n+CMS ERROR: 500\r\n" : "\r\n+CMGS: 7\r\n\r\nOK\r\n");
			n = 0;
			text = 0;
		} else if (!text && c == '\r') {
			b[n] = 0;
			n = 0;
			printf("command %s\n", b);
			fflush(stdout);
			if (!strncmp(b, "AT+CMGS=", 8)) {
				say("\r\n> ");
				text = 1;
			} else
				say(!strcmp(b, "AT") || !strcmp(b, "AT+CMGF=1") ? "\r\nOK\r\n" : "\r\nERROR\r\n");
		} else if (n < sizeof b - 1)
			b[n++] = c;
	}
	return 0;
}
