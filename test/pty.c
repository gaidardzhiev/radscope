/*
 * Copyright (C) 2026 Ivan Gaydardzhiev
 * SPDX-License-Identifier: GPL-3.0-only
 */

#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

static int cols = 80, rows = 24, cx, cy, alt, hidden, nowrap, unk, m, s;
static char (*g)[5], (*sv)[5];
static long bytes, frames;
static int st, np, par[16], priv;
static char u8[5];
static int un, ul;
static pid_t pid;
static FILE *raw;

static void
blank(void)
{
	int i;

	for (i = 0; i < cols * rows; i++)
		strcpy(g[i], " ");
}

static void
resize(int c, int r)
{
	char (*n)[5] = calloc(c * r, 5);
	int i, j;

	for (i = 0; i < r; i++)
		for (j = 0; j < c; j++)
			strcpy(n[i * c + j], g && i < rows && j < cols ? g[i * cols + j] : " ");
	free(g);
	g = n;
	cols = c;
	rows = r;
}

static void
putch(const char *c)
{
	if (cx >= cols) {
		if (nowrap)
			cx = cols - 1;
		else {
			cx = 0;
			cy++;
		}
	}
	if (cy >= rows) {
		memmove(g, g + cols, (rows - 1) * cols * 5);
		for (cy = rows - 1, cx = 0; cx < cols; cx++)
			strcpy(g[cy * cols + cx], " ");
		cx = 0;
	}
	strcpy(g[cy * cols + cx], c);
	cx++;
}

static void
csi(int c)
{
	int a = np > 0 && par[0] ? par[0] : 1, b = np > 1 && par[1] ? par[1] : 1, i;

	switch (c) {
	case 'H': cy = a - 1 < rows ? a - 1 : rows - 1; cx = b - 1 < cols ? b - 1 : cols - 1; break;
	case 'C': cx += a; break;
	case 'J':
		if (par[0] == 2)
			blank();
		else
			unk++;
		break;
	case 'K':
		for (i = cx; i < cols; i++)
			strcpy(g[cy * cols + i], " ");
		break;
	case 'm': break;
	case 'h': case 'l':
		if (!priv) {
			unk++;
			break;
		}
		if (par[0] == 1049) {
			if (c == 'h' && !alt) {
				sv = malloc(cols * rows * 5);
				memcpy(sv, g, cols * rows * 5);
				blank();
			}
			alt = c == 'h';
		} else if (par[0] == 25)
			hidden = c == 'l';
		else if (par[0] == 7)
			nowrap = c == 'l';
		else
			unk++;
		break;
	default: unk++;
	}
}

static void
eat(unsigned char c)
{
	char b[2] = {0, 0};

	bytes++;
	if (st == 1) {
		st = c == '[' ? 2 : 0;
		unk += !st;
		np = priv = 0;
		memset(par, 0, sizeof par);
		return;
	}
	if (st == 2) {
		if (c == '?')
			priv = 1;
		else if (c >= '0' && c <= '9') {
			np += !np;
			par[np - 1] = par[np - 1] * 10 + c - '0';
		} else if (c == ';') {
			np += !np;
			if (np < 16)
				np++;
		} else {
			csi(c);
			st = 0;
		}
		return;
	}
	if (ul) {
		u8[un++] = c;
		if (un == ul) {
			u8[un] = 0;
			ul = 0;
			putch(u8);
		}
		return;
	}
	if (c >= 0xc0) {
		ul = c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : 2;
		u8[0] = c;
		un = 1;
	} else if (c == 27)
		st = 1;
	else if (c == '\n')
		cy++;
	else if (c == '\r')
		cx = 0;
	else if (c >= 32) {
		b[0] = c;
		putch(b);
	} else
		unk++;
}

static double
now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static void
pump(double ms, const char *want)
{
	double e = now() + ms;
	struct pollfd p = {m, POLLIN, 0};
	unsigned char b[65536];
	ssize_t n;
	int i, j;
	char *l;

	for (;;) {
		if (want) {
			for (i = 0; i < rows; i++) {
				l = calloc(cols, 5);
				for (j = 0; j < cols; j++)
					strcat(l, g[i * cols + j]);
				j = strstr(l, want) != 0;
				free(l);
				if (j)
					return;
			}
		}
		if (now() >= e)
			break;
		if (poll(&p, 1, 20) > 0) {
			n = read(m, b, sizeof b);
			if (n <= 0) {
				if (want)
					break;
				usleep(10000);
				continue;
			}
			if (raw)
				fwrite(b, 1, n, raw);
			frames++;
			for (i = 0; i < n; i++)
				eat(b[i]);
		}
	}
	if (want)
		printf("MISSING %s\n", want);
}

static void
screen(void)
{
	int i, j, e;

	for (i = 0; i < rows; i++) {
		for (e = cols; e > 0 && !strcmp(g[i * cols + e - 1], " "); e--)
			;
		for (j = 0; j < e; j++)
			fputs(g[i * cols + j], stdout);
		putchar('\n');
	}
}

static int
alive(int *code)
{
	int w;

	if (pid > 0 && waitpid(pid, &w, WNOHANG) == pid) {
		*code = WIFEXITED(w) ? WEXITSTATUS(w) : 128 + WTERMSIG(w);
		pid = 0;
	}
	return pid > 0;
}

int
main(int argc, char **argv)
{
	struct termios a, b;
	struct winsize w = {24, 80, 0, 0};
	int i = 1, code = -1, k, n;
	double t;

	if (argc < 4) {
		fprintf(stderr, "usage: pty COLSxROWS action... -- command\n"
			"actions: wait:ms want:text send:text size:CxR sig:n screen state exit:ms bytes raw:file sh:command\n");
		return 2;
	}
	sscanf(argv[i++], "%dx%d", &cols, &rows);
	for (n = i; n < argc && strcmp(argv[n], "--"); n++)
		;
	if (n >= argc - 1)
		return 2;
	k = cols;
	cols = 0;
	resize(k, rows);
	w.ws_col = cols;
	w.ws_row = rows;
	m = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
	grantpt(m);
	unlockpt(m);
	s = open(ptsname(m), O_RDWR | O_NOCTTY | O_CLOEXEC);
	ioctl(m, TIOCSWINSZ, &w);
	tcgetattr(s, &a);
	pid = fork();
	if (!pid) {
		setsid();
		ioctl(s, TIOCSCTTY, 0);
		dup2(s, 0);
		dup2(s, 1);
		dup2(s, 2);
		execvp(argv[n + 1], argv + n + 1);
		_exit(127);
	}
	for (; i < n; i++) {
		char *v = strchr(argv[i], ':');
		v = v ? v + 1 : argv[i];
		if (!strncmp(argv[i], "wait:", 5))
			pump(atof(v), 0);
		else if (!strncmp(argv[i], "want:", 5))
			pump(10000, v);
		else if (!strncmp(argv[i], "send:", 5)) {
			for (; *v; v++) {
				char c = *v;
				if (c == '\\' && v[1]) {
					v++;
					c = *v == 'r' ? '\r' : *v == 'e' ? 27 : *v == 't' ? '\t' : *v == '^' ? *++v & 31 : *v;
				}
				if (write(m, &c, 1) < 0)
					perror("write");
				pump(15, 0);
			}
		} else if (!strncmp(argv[i], "size:", 5)) {
			int c, r;
			sscanf(v, "%dx%d", &c, &r);
			resize(c, r);
			w.ws_col = c;
			w.ws_row = r;
			ioctl(m, TIOCSWINSZ, &w);
		} else if (!strncmp(argv[i], "sig:", 4))
			kill(pid, atoi(v));
		else if (!strncmp(argv[i], "sh:", 3)) {
			char e[32];
			snprintf(e, sizeof e, "%d", (int)pid);
			setenv("PTYPID", e, 1);
			fflush(stdout);
			k = system(v);
			(void)k;
		} else if (!strncmp(argv[i], "raw:", 4))
			raw = fopen(v, "w");
		else if (!strcmp(argv[i], "screen"))
			screen();
		else if (!strcmp(argv[i], "bytes")) {
			printf("bytes %ld\n", bytes);
			bytes = 0;
		} else if (!strncmp(argv[i], "exit:", 5)) {
			for (t = now() + atof(v); alive(&code) && now() < t; )
				pump(20, 0);
			pump(50, 0);
			printf("exit %d\n", code);
		} else if (!strcmp(argv[i], "state")) {
			tcgetattr(s, &b);
			printf("termios %s, alternate screen %s, cursor %s, wrap %s, unknown sequences %d\n",
				a.c_iflag == b.c_iflag && a.c_oflag == b.c_oflag && a.c_lflag == b.c_lflag && a.c_cflag == b.c_cflag && !memcmp(a.c_cc, b.c_cc, sizeof a.c_cc) ? "same" : "changed",
				alt ? "on" : "off", hidden ? "hidden" : "shown", nowrap ? "off" : "on", unk);
		} else {
			fprintf(stderr, "pty: unknown action %s\n", argv[i]);
			return 2;
		}
	}
	if (raw)
		fclose(raw);
	if (alive(&code)) {
		kill(pid, SIGTERM);
		usleep(200000);
		if (alive(&code))
			kill(pid, SIGKILL);
	}
	return 0;
}
