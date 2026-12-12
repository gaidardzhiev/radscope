/*
 * Copyright (C) 2026 Ivan Gaydardzhiev
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "rs.h"
#include <dirent.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <termios.h>

static char tmp[1024], dir[1024];
static const int size[][2] = {{80, 24}, {120, 40}, {200, 60}};

struct use {
	double wall, cpu;
	long rss;
	int st;
};

static void
row(const char *what, const char *name, double v, const char *unit)
{
	printf("%s\t%s\t%.4g\t%s\n", what, name, v, unit);
	fflush(stdout);
}

static pid_t
start(char *const *av, int in, int out, int err)
{
	pid_t p = fork();

	if (p < 0)
		die(EFAIL, "fork: %s", strerror(errno));
	if (p)
		return p;
	setsid();
	if (dup2(in, 0) < 0 || dup2(out, 1) < 0 || dup2(err, 2) < 0)
		_exit(127);
	if (isatty(0))
		ioctl(0, TIOCSCTTY, 0);
	execv("/proc/self/exe", av);
	_exit(127);
}

static struct use
finish(pid_t p, int64_t t0)
{
	struct rusage r;
	struct use u;

	while (wait4(p, &u.st, 0, &r) < 0 && errno == EINTR)
		;
	u.wall = (mono_us() - t0) / 1e6;
	u.cpu = r.ru_utime.tv_sec + r.ru_stime.tv_sec + (r.ru_utime.tv_usec + r.ru_stime.tv_usec) / 1e6;
	u.rss = r.ru_maxrss;
	return u;
}

static int
opn(const char *p, int fl)
{
	int fd = open(p, fl | O_CLOEXEC, 0600);

	if (fd < 0)
		die(EFAIL, "%s: %s", p, strerror(errno));
	return fd;
}

static struct use
one(const char *in, const char *out, char *const *av)
{
	int i = opn(in, O_RDONLY), o = opn(out, O_WRONLY | O_CREAT | O_TRUNC), e = opn("/dev/null", O_WRONLY);
	int64_t t0 = mono_us();
	struct use u = finish(start(av, i, o, e), t0);

	close(i);
	close(o);
	close(e);
	if (!WIFEXITED(u.st) || WEXITSTATUS(u.st))
		die(EFAIL, "%s %s failed", av[1], av[2] ? av[2] : "");
	return u;
}

static double
lines(const char *p)
{
	static char b[65536];
	int fd = opn(p, O_RDONLY);
	double n = 0;
	ssize_t k, i;

	while ((k = read(fd, b, sizeof b)) > 0)
		for (i = 0; i < k; i++)
			n += b[i] == '\n';
	close(fd);
	return n;
}

static void
through(double secs)
{
	char in[1100], T[32], prog[1100];
	struct stat st;
	struct use u;
	double n;
	size_t i;
	char *gen[] = {"radscope", "src", "fake", "-S", "1", "-T", T, "-w", "59.3,18.0;59.4,18.2;59.3,18.0:5", 0};
	char *c[][8] = {
		{"radscope", "merge", "-", 0}, {"radscope", "stat", 0}, {"radscope", "detect", 0}, {"radscope", "run", prog, 0},
		{"radscope", "cells", 0}, {"radscope", "alert", 0}, {"radscope", "view", "strip", "--dump", "-s", "120x40", 0}
	};
	static const char *const nm[] = {"merge", "stat", "detect", "run stat.rad", "cells", "alert", "view strip"};

	snprintf(in, sizeof in, "%s/in", tmp);
	snprintf(prog, sizeof prog, "%s/prog/stat.rad", dir);
	snprintf(T, sizeof T, "%.0f", secs);
	u = one("/dev/null", in, gen);
	n = lines(in);
	row("throughput", "src fake", n / u.wall, "records/s");
	for (i = 0; i < LEN(c); i++) {
		if (i == 3 && access(prog, R_OK))
			continue;
		u = one(in, "/dev/null", c[i]);
		row("throughput", nm[i], n / u.wall, "records/s");
		row("cpu", nm[i], u.cpu / n * 1e6, "us/record");
		row("memory", nm[i], u.rss, "KiB peak");
	}
	if (!stat(in, &st))
		row("archive", "simulated counter and position, 1 s", st.st_size / secs * 86400 / 1048576, "MiB/day");
}

static void
growth(double secs)
{
	char tty[1100], out[1100], T[32];
	char *em[] = {"radscope", "emu", "-l", tty, 0};
	char *ac[] = {"radscope", "src", "gc03", "-T", T, tty, "1", 0};
	int n = opn("/dev/null", O_RDWR), o, i;
	struct stat st;
	struct use u;
	int64_t t0;
	pid_t p, q;

	snprintf(tty, sizeof tty, "%s/tty", tmp);
	snprintf(out, sizeof out, "%s/gc", tmp);
	snprintf(T, sizeof T, "%.0f", secs);
	p = start(em, n, n, n);
	for (i = 0; i < 200 && lstat(tty, &st); i++)
		msleep(10);
	o = opn(out, O_WRONLY | O_CREAT | O_TRUNC);
	t0 = mono_us();
	q = start(ac, n, o, n);
	u = finish(q, t0);
	kill(p, SIGKILL);
	finish(p, t0);
	close(o);
	close(n);
	if (!WIFEXITED(u.st) || WEXITSTATUS(u.st) || stat(out, &st))
		die(EFAIL, "src gc03 failed");
	row("archive", "driver with the emulator, 1 s", st.st_size / u.wall * 86400 / 1048576, "MiB/day");
	row("cpu", "src gc03, 1 s", u.cpu / u.wall * 100, "% of one core");
	row("memory", "src gc03", u.rss, "KiB peak");
}

static void
frames(const char *type, double secs)
{
	char in[1100], map[1100], b[65536], name[64], want[32];
	char *av[] = {"radscope", "view", (char *)type, "--ipc", "-m", "braille", 0, 0, 0};
	int to[2], fr[2], z, e, k, seq, fd, m = !strcmp(type, "map");
	size_t n;
	ssize_t r;
	double bytes;
	int64_t t0, t1;
	struct use u;
	FILE *f;
	pid_t p;

	snprintf(in, sizeof in, "%s/in", tmp);
	snprintf(map, sizeof map, "map=%s/share/world.rmap", dir);
	if (m) {
		av[6] = "-o";
		av[7] = map;
		if (access(map + 4, R_OK))
			return;
	}
	for (z = 0; z < LEN(size); z++) {
		if (pipe2(to, O_CLOEXEC) || pipe2(fr, O_CLOEXEC))
			die(EFAIL, "pipe: %s", strerror(errno));
		e = opn("/dev/null", O_WRONLY);
		p = start(av, to[0], fr[1], e);
		close(to[0]);
		close(fr[1]);
		close(e);
		fd = opn(in, O_RDONLY);
		for (k = 0; k < 40 && (r = read(fd, b, sizeof b)) > 0; k++)
			if (wrall(to[1], b, r))
				die(EFAIL, "view %s failed", type);
		close(fd);
		f = fdopen(fr[0], "r");
		if (!f)
			die(EFAIL, "out of memory");
		dprintf(to[1], "\n!size\t%d\t%d\n", size[z][0], size[z][1]);
		bytes = 0;
		t0 = t1 = 0;
		for (seq = 1; !t0 || mono_us() - t0 < secs * 1e6; seq++) {
			if (m)
				dprintf(to[1], "!key\t%c\n", "lhjk"[seq % 4]);
			else
				dprintf(to[1], "!cursor\t%d.000\n", 1700000000 + seq % 1000);
			dprintf(to[1], "!draw\t%d\n", seq);
			n = snprintf(want, sizeof want, "E\t%d\n", seq);
			do {
				if (!fgets(b, sizeof b, f))
					die(EFAIL, "view %s ended", type);
				if (t0)
					bytes += strlen(b);
			} while (strncmp(b, want, n));
			t1 = mono_us();
			if (!t0) {
				t0 = t1;
				seq = 1;
			}
		}
		dprintf(to[1], "!quit\n");
		close(to[1]);
		u = finish(p, t0);
		fclose(f);
		snprintf(name, sizeof name, "view %s %dx%d", type, size[z][0], size[z][1]);
		row("frames", name, (seq - 2) / ((t1 - t0) / 1e6), "frames/s, as fast as possible");
		row("protocol", name, bytes / (seq - 2), "bytes/frame");
		row("memory", name, u.rss, "KiB peak");
	}
}

static double
pss(pid_t root)
{
	static int pid[4096], up[4096], in[4096];
	char p[300], b[512], *q;
	int n = 0, i, j, more = 1;
	double kib = 0, v;
	struct dirent *d;
	DIR *s = opendir("/proc");
	FILE *f;

	while (s && (d = readdir(s)) && n < 4096) {
		if (*d->d_name < '1' || *d->d_name > '9')
			continue;
		snprintf(p, sizeof p, "/proc/%.200s/stat", d->d_name);
		f = fopen(p, "r");
		if (!f)
			continue;
		if (fgets(b, sizeof b, f) && (q = strrchr(b, ')')) && sscanf(q + 1, " %*c %d", &up[n]) == 1) {
			pid[n] = atoi(d->d_name);
			in[n] = pid[n] == root;
			n++;
		}
		fclose(f);
	}
	if (s)
		closedir(s);
	while (more)
		for (more = i = 0; i < n; i++)
			for (j = 0; j < n && !in[i]; j++)
				if (in[j] && pid[j] == up[i])
					in[i] = more = 1;
	for (i = 0; i < n; i++) {
		if (!in[i])
			continue;
		snprintf(p, sizeof p, "/proc/%d/smaps_rollup", pid[i]);
		f = fopen(p, "r");
		while (f && fgets(b, sizeof b, f))
			if (sscanf(b, "Pss: %lf", &v) == 1)
				kib += v;
		if (f)
			fclose(f);
	}
	return kib;
}

static void
drain(int fd, double secs, double *bytes)
{
	static char b[65536];
	int64_t t0 = mono_us();
	struct pollfd p;
	ssize_t n;

	p.fd = fd;
	p.events = POLLIN;
	while (mono_us() - t0 < secs * 1e6) {
		if (poll(&p, 1, 20) <= 0)
			continue;
		n = read(fd, b, sizeof b);
		if (n <= 0)
			return;
		*bytes += n;
	}
}

static void
console(const char *layout, const char *src, int rate, double secs)
{
	char lay[1100], def[300], cmd[32], err[1100], name[100], b[256];
	char *av[] = {"radscope", "ui", "-P", "-m", "braille", "-C", "true", "-c", cmd, "-D", def, lay, 0};
	int z, m, s, e;
	double bytes, kib, fr, t;
	struct winsize w;
	struct use u;
	int64_t t0;
	pid_t p;
	FILE *f;

	snprintf(lay, sizeof lay, "%s/layout/%s", dir, layout);
	snprintf(def, sizeof def, "in=%s", src);
	snprintf(cmd, sizeof cmd, "set fps %d", rate);
	snprintf(err, sizeof err, "%s/err", tmp);
	if (access(lay, R_OK))
		return;
	for (z = 0; z < LEN(size); z++) {
		memset(&w, 0, sizeof w);
		w.ws_col = size[z][0];
		w.ws_row = size[z][1];
		m = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
		if (m < 0 || grantpt(m) || unlockpt(m))
			die(EFAIL, "pseudo-terminal: %s", strerror(errno));
		s = opn(ptsname(m), O_RDWR | O_NOCTTY);
		ioctl(s, TIOCSWINSZ, &w);
		e = opn(err, O_WRONLY | O_CREAT | O_TRUNC);
		t0 = mono_us();
		p = start(av, s, s, e);
		close(e);
		bytes = 0;
		drain(m, 3, &bytes);
		kib = bytes = 0;
		drain(m, secs, &bytes);
		kib = pss(p);
		if (write(m, ":quit\r", 6) != 6)
			die(EFAIL, "pseudo-terminal: %s", strerror(errno));
		t = 0;
		drain(m, 1, &t);
		u = finish(p, t0);
		close(s);
		close(m);
		b[0] = 0;
		fr = t = 0;
		f = fopen(err, "r");
		while (f && fgets(b, sizeof b, f))
			if (sscanf(b, "%lf frames %lf s", &fr, &t) == 2)
				break;
		if (f)
			fclose(f);
		if (!(t > 0))
			die(EFAIL, "ui did not report its frames: %s", b);
		snprintf(name, sizeof name, "ui %s %dx%d, limit %d", layout, size[z][0], size[z][1], rate);
		row("frames", name, fr / t, "frames/s");
		row("terminal", name, bytes / secs / 1024, "KiB/s");
		row("cpu", name, u.cpu / u.wall * 100, "% of one core, all processes");
		row("memory", name, kib, "KiB proportional, all processes");
	}
}

static void
clean(void)
{
	static const char *const f[] = {"in", "gc", "tty", "err"};
	char p[1100];
	int i;

	for (i = 0; i < LEN(f); i++) {
		snprintf(p, sizeof p, "%s/%s", tmp, f[i]);
		unlink(p);
	}
	rmdir(tmp);
}

static const char hbench[] =
	"usage: radscope bench [-n secs] [-t secs] [-q]\n"
	"measure on this computer: throughput, CPU time and memory of the stream commands,\n"
	"growth of the archive, and frame rate, CPU time, memory and terminal output of views\n"
	"and console at 80x24, 120x40 and 200x60; the data are simulated\n"
	"  -n secs  length of the simulated stream, default 200000\n"
	"  -t secs  length of each measurement over time, default 5\n"
	"  -q       without the console\n"
	"writes kind, name, value and unit separated by tabs\n";

int
cbench(int argc, char **argv)
{
	static const char *const v[] = {"strip", "hist", "grid", "map"};
	const char *t = getenv("TMPDIR");
	double n = 200000, secs = 5;
	int c, i, quick = 0;
	ssize_t k;
	char *e;

	if (cmdhelp(argc, argv, hbench))
		return EOK;
	while ((c = getopt(argc, argv, "n:t:qh")) != -1)
		switch (c) {
		case 'n': n = num(optarg); break;
		case 't': secs = num(optarg); break;
		case 'q': quick = 1; break;
		default: usage(hbench);
		}
	if (optind != argc || !(n >= 1000) || !(secs >= 1))
		usage(hbench);
	k = readlink("/proc/self/exe", dir, sizeof dir - 1);
	dir[k > 0 ? k : 0] = 0;
	e = strrchr(dir, '/');
	if (e)
		*e = 0;
	snprintf(tmp, sizeof tmp, "%.1000s/radscope-bench.XXXXXX", t && *t ? t : "/tmp");
	if (!mkdtemp(tmp))
		die(EFAIL, "%s: %s", tmp, strerror(errno));
	atexit(clean);
	signal(SIGPIPE, SIG_IGN);
	through(n);
	growth(secs * 2);
	for (i = 0; i < LEN(v); i++)
		frames(v[i], secs);
	if (!quick) {
		console("monitor", "!radscope src fake -r 60 -T 0 -k 153.8", 10, secs);
		console("monitor", "!radscope src fake -r 60 -T 0 -k 153.8", 60, secs);
		console("survey", "!radscope src fake -r 60 -T 0 -w '59.3,18.0;59.3,18.04;59.306,18.04;59.3,18.0:4'", 10, secs);
	}
	return fin();
}
