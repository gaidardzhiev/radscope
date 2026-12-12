/*
 * Copyright (C) 2026 Ivan Gaydardzhiev
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "rs.h"
#include <dirent.h>
#include <sys/socket.h>
#include <time.h>

static int
scmp(const void *a, const void *b)
{
	return strcmp(*(char *const *)a, *(char *const *)b);
}

int
arclist(char ***out, char **args, int n)
{
	char **v = 0, b[4096];
	int c = 0, cap = 0, i, j;
	struct stat st;
	DIR *d;
	struct dirent *e;

	for (i = 0; i < n; i++) {
		j = c;
		if (stat(args[i], &st) == 0 && S_ISDIR(st.st_mode)) {
			d = opendir(args[i]);
			if (!d)
				die(EFAIL, "%s: %s", args[i], strerror(errno));
			while ((e = readdir(d))) {
				size_t l = strlen(e->d_name);
				if (l < 4 || strcmp(e->d_name + l - 4, ".tsv"))
					continue;
				if (c == cap)
					v = realloc(v, (cap = cap * 2 + 16) * sizeof *v);
				snprintf(b, sizeof b, "%s/%s", args[i], e->d_name);
				v[c++] = strdup(b);
			}
			closedir(d);
			if (c > j)
				qsort(v + j, c - j, sizeof *v, scmp);
		} else {
			if (c == cap)
				v = realloc(v, (cap = cap * 2 + 16) * sizeof *v);
			v[c++] = strdup(args[i]);
		}
	}
	*out = v;
	return c;
}

struct arc {
	char dir[2048];
	char fn[64][16];
	int a, b;
	int wfd, rfd;
	int64_t roff;
	char *buf;
	size_t bn, bo;
	int full;
	int64_t stuck, since;
	int64_t day;
	int dirty;
	int64_t lastt;
};

#define ABUF (1 << 20)

static void
dayname(char *b, int64_t day)
{
	time_t t = day * 86400;
	struct tm tm;

	gmtime_r(&t, &tm);
	if (tm.tm_year > 8099 || tm.tm_year < -1900)
		memset(&tm, 0, sizeof tm);
	snprintf(b, 16, "%04d-%02d-%02d", (tm.tm_year + 1900) % 10000, (tm.tm_mon + 1) % 100, tm.tm_mday % 100);
}

static int
aopen(struct arc *a, const char *name, int64_t t)
{
	char p[2100], tb[32], r[128];
	struct stat st;
	char c;
	int fd, n;
	int64_t i, sz;

	snprintf(p, sizeof p, "%s/%s.tsv", a->dir, name);
	fd = open(p, O_RDWR | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
	if (fd < 0)
		return -1;
	if (fstat(fd, &st))
		st.st_size = 0;
	sz = st.st_size;
	if (sz > 0 && pread(fd, &c, 1, sz - 1) == 1 && c != '\n') {
		for (i = sz - 1; i > 0 && pread(fd, &c, 1, i - 1) == 1 && c != '\n'; i--)
			;
		n = snprintf(r, sizeof r, "\n%s\tlog\trecover\t%lld\n", tfmt(tb, t), (long long)(sz - i));
		if (wrall(fd, r, n))
			warn("%s: %s", p, strerror(errno));
		warn("%s: damaged last line of %lld bytes kept", p, (long long)(sz - i));
		sz++;
	}
	a->wfd = fd;
	if (a->a == a->b)
		a->roff = sz;
	memcpy(a->fn[a->b++ % 64], name, 11);
	return 0;
}

static int
aflush(struct arc *a)
{
	ssize_t k;

	while (a->bo < a->bn) {
		k = write(a->wfd, a->buf + a->bo, a->bn - a->bo);
		if (k < 0 && errno == EINTR)
			continue;
		if (k <= 0) {
			if (!a->full) {
				a->full = 1;
				a->since = mono_us();
				warn("cannot write archive: %s; keeping %lu bytes and retrying", strerror(errno), (unsigned long)(a->bn - a->bo));
			}
			a->stuck = a->bn - a->bo;
			return -1;
		}
		a->bo += k;
		a->dirty = 1;
	}
	a->bn = a->bo = 0;
	if (a->full) {
		char tb[32];
		a->bn = snprintf(a->buf, 256, "%s\tlog\tdisk\tresumed after %lld s\t%lld\n", tfmt(tb, a->lastt), (long long)((mono_us() - a->since) / 1000000), (long long)a->stuck);
		a->full = 0;
		warn("archive writable again");
	}
	return 0;
}

static const char hlog[] =
	"usage: radscope log [-f secs] [-q] <dir>\n"
	"append every input line to <dir>/YYYY-MM-DD.tsv, then copy it to standard output\n"
	"  -f secs  fsync at most this often, default 10; 0 after every batch; -1 never\n"
	"  -q       no output\n"
	"a slow reader of the output never delays the archive: the copy is read back from\n"
	"the archive at the reader's pace. With a full disk input is held back after 1 MiB\n"
	"and writing is retried every second.\n";

int
carch(int argc, char **argv)
{
	static struct arc a;
	static struct rec r;
	static struct lr l;
	int c, q = 0, k, ow = 1, done = 0, pn = 0, po = 0;
	double fs = 10;
	int64_t day, lastf, lastt = 0;
	char *s, name[16];
	static char ob[65536];
	size_t n;
	struct pollfd p[2];
	struct stat st;

	if (cmdhelp(argc, argv, hlog))
		return EOK;
	while ((c = getopt(argc, argv, "f:qh")) != -1)
		switch (c) {
		case 'f': fs = num(optarg); break;
		case 'q': q = 1; break;
		default: usage(hlog);
		}
	if (optind != argc - 1 || strlen(argv[optind]) > 2000)
		usage(hlog);
	strcpy(a.dir, argv[optind]);
	if (mkdir(a.dir, 0755) && errno != EEXIST)
		die(EFAIL, "%s: %s", a.dir, strerror(errno));
	if (stat(a.dir, &st) || !S_ISDIR(st.st_mode))
		die(EFAIL, "%s: not a directory", a.dir);
	signal(SIGPIPE, SIG_IGN);
	signal(SIGXFSZ, SIG_IGN);
	sigs();
	a.wfd = a.rfd = -1;
	a.day = INT64_MIN;
	a.buf = xalloc(ABUF);
	nonblock(0);
	lrinit(&l, 0, 1);
	if (q)
		ow = 0;
	lastf = mono_us();
	while (!done || a.bo < a.bn || (ow && (pn > po || a.rfd >= 0 || a.a != a.b))) {
		k = -1;
		while (!done && a.bn + LMAX * 5 < ABUF && a.b - a.a < 60 && (k = lrget(&l, &s, &n)) != -1) {
			if (k == 0) {
				done = 1;
				break;
			}
			if (k == -2) {
				char tb[32];
				a.bn += sprintf(a.buf + a.bn, "%s\tlog\tbad\t1\tline too long or unterminated\n", tfmt(tb, lastt));
				if (a.wfd < 0) {
					dayname(name, lastt / 86400000);
					a.day = lastt / 86400000;
					if (aopen(&a, name, lastt))
						die(EFAIL, "%s: %s", a.dir, strerror(errno));
				}
				continue;
			}
			day = a.day;
			if (rparse(&r, s, n) == 0) {
				lastt = a.lastt = r.t;
				day = r.t >= 0 ? r.t / 86400000 : -((-r.t + 86399999) / 86400000);
			}
			if (a.wfd < 0 || day > a.day) {
				if (day == INT64_MIN)
					day = now_ms() / 86400000;
				if (a.wfd >= 0) {
					if (aflush(&a)) {
						while (!quit && aflush(&a))
							msleep(1000);
					}
					if (fs >= 0)
						fsync(a.wfd);
					close(a.wfd);
				}
				dayname(name, day);
				if (aopen(&a, name, lastt))
					die(EFAIL, "%s/%s: %s", a.dir, name, strerror(errno));
				a.day = day;
			}
			memcpy(a.buf + a.bn, s, n);
			a.bn += n;
			a.buf[a.bn++] = '\n';
		}
		if (a.bn > a.bo)
			aflush(&a);
		if (a.dirty && fs >= 0 && (done || mono_us() - lastf >= fs * 1e6)) {
			if (fsync(a.wfd) == 0)
				a.dirty = 0;
			lastf = mono_us();
		}
		if (ow && pn == po) {
			pn = po = 0;
			if (a.rfd < 0 && a.a != a.b) {
				char b[2100];
				snprintf(b, sizeof b, "%s/%s.tsv", a.dir, a.fn[a.a % 64]);
				a.rfd = open(b, O_RDONLY | O_CLOEXEC);
				if (a.rfd < 0)
					die(EFAIL, "%s: %s", b, strerror(errno));
			}
			if (a.rfd >= 0) {
				ssize_t z = pread(a.rfd, ob, sizeof ob, a.roff);
				if (z > 0) {
					pn = z;
					a.roff += z;
				} else if (a.b - a.a > 1 || (done && a.bo == a.bn)) {
					close(a.rfd);
					a.rfd = -1;
					a.roff = 0;
					a.a++;
				}
			}
		}
		p[0].fd = done || a.bn + LMAX * 5 >= ABUF || a.b - a.a >= 60 ? -1 : 0;
		p[0].events = POLLIN;
		p[1].fd = ow && pn > po ? 1 : -1;
		p[1].events = POLLOUT;
		p[0].revents = p[1].revents = 0;
		if (p[0].fd >= 0 || p[1].fd >= 0 || a.full)
			poll(p, 2, pn > po && p[1].fd < 0 ? 0 : a.full ? 1000 : done ? 100 : a.dirty ? 1000 : 60000);
		if (p[1].revents) {
			ssize_t z = write(1, ob + po, pn - po > 4096 ? 4096 : pn - po);
			if (z > 0)
				po += z;
			else if (z < 0 && errno != EAGAIN && errno != EINTR) {
				warn("output closed, the archive continues");
				ow = 0;
			}
		}
		if (quit && !done)
			done = 1;
		if (quit && a.full) {
			warn("%lu bytes not written", (unsigned long)(a.bn - a.bo));
			return EFAIL;
		}
	}
	if (a.wfd >= 0) {
		if (fs >= 0)
			fsync(a.wfd);
		if (close(a.wfd))
			return EFAIL;
	}
	return EOK;
}

struct in {
	struct fd f;
	const char *spec;
	struct lr l;
	struct rec r;
	int head, eof, late;
	char src[64];
	int64_t last, wait;
	int64_t g0;
};

static const char hmerge[] =
	"usage: radscope merge [-t secs] <input> ...\n"
	"merge record streams in time order\n"
	"  input    file, named pipe, socket of `serve', - for standard input, or !command\n"
	"  -t secs  do not wait longer than this for a silent source: release the others,\n"
	"           write a gap record for it; records it delivers too late become `late'\n"
	"           records. Default 0: wait for ever. Files are never late.\n";

int
cmerge(int argc, char **argv)
{
	struct in *in, *m;
	int c, i, n, k, miss, live;
	double tmo = 0;
	int64_t wm = NOTIME, now, left, w;
	char *s, a[32], b[32], e[LMAX];
	size_t len;
	struct pollfd p[32];

	if (cmdhelp(argc, argv, hmerge))
		return EOK;
	while ((c = getopt(argc, argv, "t:h")) != -1)
		switch (c) {
		case 't': tmo = num(optarg); break;
		default: usage(hmerge);
		}
	n = argc - optind;
	if (n < 1 || n > 32)
		usage(hmerge);
	sigs();
	in = xalloc(n * sizeof *in);
	for (i = 0; i < n; i++) {
		in[i].spec = argv[optind + i];
		if (specopen(&in[i].f, in[i].spec, 0))
			die(EFAIL, "%s: %s", in[i].spec, strerror(errno));
		if (!in[i].f.reg)
			nonblock(in[i].f.fd);
		lrinit(&in[i].l, in[i].f.fd, 1);
		in[i].last = NOTIME;
		in[i].wait = mono_us();
		scpy(in[i].src, *in[i].spec == '!' ? "cmd" : in[i].spec, sizeof in[i].src);
	}
	for (;;) {
		miss = live = 0;
		now = mono_us();
		w = INT64_MAX;
		for (i = 0; i < n; i++) {
			m = &in[i];
			while (!m->eof && !m->head) {
				k = lrget(&m->l, &s, &len);
				if (k == -1)
					break;
				if (k == 0) {
					m->eof = 1;
					break;
				}
				if (k == -2 || rparse(&m->r, s, len)) {
					put(wm == NOTIME ? 0 : wm, "merge", "bad", "1\t%d", i);
					continue;
				}
				if (!m->src[0] || m->last == NOTIME)
					scpy(m->src, m->r.f[1], sizeof m->src);
				if (wm != NOTIME && m->r.t < wm) {
					esc(e, 3900, m->r.line, m->r.len);
					put(wm, "merge", "late", "%s", e);
					m->wait = now;
					continue;
				}
				if (m->late) {
					put(wm, "merge", "gap", "%s\t%s\tlate:%s", tfmt(a, m->g0), tfmt(b, m->r.t), m->src);
					m->late = 0;
				}
				m->head = 1;
			}
			if (m->eof || m->head) {
				live += m->head;
				continue;
			}
			live++;
			if (m->late)
				continue;
			miss++;
			left = m->wait + (int64_t)(tmo * 1e6) - now;
			if (left < w)
				w = left;
		}
		if (!live || quit)
			break;
		m = 0;
		for (i = 0; i < n; i++)
			if (in[i].head && (!m || in[i].r.t < m->r.t))
				m = &in[i];
		if (miss && m && tmo > 0 && w <= 0) {
			for (i = 0; i < n; i++)
				if (!in[i].eof && !in[i].head && !in[i].late && in[i].wait + (int64_t)(tmo * 1e6) <= now) {
					in[i].late = 1;
					in[i].g0 = in[i].last != NOTIME ? in[i].last : m->r.t;
					wm = wm == NOTIME ? m->r.t : wm;
					put(wm, "merge", "gap", "%s\t%s\tlate:%s", tfmt(a, in[i].g0), tfmt(b, m->r.t), in[i].src);
				}
			continue;
		}
		if (m && !miss) {
			rput(stdout, &m->r);
			wm = m->last = m->r.t;
			m->head = 0;
			m->wait = now;
			continue;
		}
		fflush(stdout);
		for (i = 0; i < n; i++) {
			p[i].fd = in[i].eof || in[i].head ? -1 : in[i].f.fd;
			p[i].events = POLLIN;
		}
		poll(p, n, m && tmo > 0 ? (int)(w / 1000 + 1) : 1000);
	}
	for (i = 0; i < n; i++)
		specclose(&in[i].f);
	free(in);
	return fin();
}

static int
follow(char *path)
{
	static char b[65536];
	char **v, *e;
	char cur[1024] = "";
	int i, n, fd = -1, last, skip = 0;
	size_t len = 0;
	ssize_t k;

	sigs();
	while (!quit) {
		n = arclist(&v, &path, 1);
		for (i = 0; i < n && cur[0] && strcmp(v[i], cur) <= 0; i++)
			;
		last = i == n;
		if (fd < 0 && i < n) {
			fd = open(v[i], O_RDONLY | O_CLOEXEC);
			if (fd < 0)
				die(EFAIL, "%s: %s", v[i], strerror(errno));
			scpy(cur, v[i], sizeof cur);
			len = 0;
			last = i == n - 1;
		}
		for (i = 0; i < n; i++)
			free(v[i]);
		free(v);
		while (fd >= 0 && !quit && (k = read(fd, b + len, sizeof b - len)) > 0) {
			len += k;
			e = memrchr(b, '\n', len);
			if (!e && len == sizeof b) {
				skip = 1;
				len = 0;
			}
			if (!e)
				continue;
			e++;
			if (skip) {
				char *q = (char *)memchr(b, '\n', len) + 1;
				warn("%s: overlong line skipped", cur);
				skip = 0;
				fwrite(q, 1, e - q, stdout);
			} else
				fwrite(b, 1, e - b, stdout);
			if (ferror(stdout))
				return EFAIL;
			memmove(b, e, b + len - e);
			len = b + len - e;
		}
		if (fflush(stdout))
			return EFAIL;
		if (fd >= 0 && !last) {
			close(fd);
			fd = -1;
			continue;
		}
		msleep(100);
	}
	return fin();
}

static const char hreplay[] =
	"usage: radscope replay [-s speed] [-p] [-k] [-f from] [-u until] <file | dir> ...\n"
	"       radscope replay -F <file | dir>\n"
	"write recorded streams unchanged, at the pace at which they were recorded\n"
	"  -s speed  multiple of real time, default 1; 0 as fast as possible\n"
	"  -p        start paused\n"
	"  -k        read keys from standard input (always when it is a terminal):\n"
	"            space pause, n or s single step, + and - speed, q quit\n"
	"  -f, -u    UNIX times\n"
	"  -F        write everything at once, then go on with what is appended, also in\n"
	"            new files of the directory; this reads an archive while `log' writes it\n"
	"a directory stands for its .tsv files in order\n";

int
creplay(int argc, char **argv)
{
	static struct lr l;
	static struct rec r;
	char **v, *s, ch;
	int c, n, i, k, keys = 0, fol = 0, pause = 0, step = 0, fd, ke = 0;
	double sp = 1;
	int64_t from = NOTIME, till = INT64_MAX, d0 = NOTIME, m0 = 0, due;
	size_t len;
	struct pollfd p;

	if (cmdhelp(argc, argv, hreplay))
		return EOK;
	while ((c = getopt(argc, argv, "s:pkf:u:Fh")) != -1)
		switch (c) {
		case 's': sp = num(optarg); break;
		case 'F': fol = 1; break;
		case 'p': pause = 1; break;
		case 'k': keys = 1; break;
		case 'f': from = llround(num(optarg) * 1000); break;
		case 'u': till = llround(num(optarg) * 1000); break;
		default: usage(hreplay);
		}
	if (optind >= argc || sp < 0)
		usage(hreplay);
	if (fol) {
		if (optind != argc - 1)
			usage(hreplay);
		return follow(argv[optind]);
	}
	if (isatty(0))
		keys = 1;
	if (pause && !keys)
		die(EUSE, "-p needs keys, see -k");
	sigs();
	n = arclist(&v, argv + optind, argc - optind);
	for (i = 0; i < n && !quit; i++) {
		fd = strcmp(v[i], "-") ? open(v[i], O_RDONLY | O_CLOEXEC) : 0;
		if (fd < 0)
			die(EFAIL, "%s: %s", v[i], strerror(errno));
		lrinit(&l, fd, 1);
		while (!quit && (k = lrget(&l, &s, &len)) != 0) {
			if (k == -1)
				continue;
			if (k == -2) {
				warn("%s: overlong line skipped", v[i]);
				continue;
			}
			if (rparse(&r, s, len)) {
				warn("%s: malformed line skipped", v[i]);
				continue;
			}
			if (r.t < from)
				continue;
			if (r.t > till)
				goto out;
			if (d0 == NOTIME) {
				d0 = r.t;
				m0 = mono_us();
			}
			for (;;) {
				due = sp > 0 ? m0 + (int64_t)((r.t - d0) * 1000.0 / sp) : 0;
				if (step || (!pause && due <= mono_us() && !(keys && !ke && sp == 0)))
					break;
				fflush(stdout);
				p.fd = keys && !ke ? 0 : -1;
				p.events = POLLIN;
				k = poll(&p, 1, pause ? -1 : sp > 0 ? (int)((due - mono_us()) / 1000 + 1) : 0);
				if (quit)
					goto out;
				if (k <= 0 || !p.revents) {
					if (!pause && sp == 0)
						break;
					if (pause && (ke || !keys))
						goto out;
					continue;
				}
				if (read(0, &ch, 1) != 1) {
					ke = 1;
					if (pause)
						goto out;
					continue;
				}
				if (ch == ' ') {
					pause = !pause;
					d0 = r.t;
					m0 = mono_us();
				} else if (ch == 'n' || ch == 's') {
					pause = 1;
					step = 1;
				} else if (ch == '+' || ch == '-') {
					d0 = sp > 0 ? d0 + (int64_t)((mono_us() - m0) * sp / 1000) : r.t;
					m0 = mono_us();
					sp = sp > 0 ? (ch == '+' ? sp * 2 : sp / 2) : 1;
					warn("speed %g", sp);
				} else if (ch == 'q')
					goto out;
			}
			step = 0;
			rput(stdout, &r);
		}
		if (fd > 0)
			close(fd);
	}
out:
	for (i = 0; i < n; i++)
		free(v[i]);
	free(v);
	return fin();
}

static const char htee[] =
	"usage: radscope tee [-a] <file> ...\n"
	"copy standard input to the files first and then to standard output\n"
	"  -a  append\n";

int
ctee(int argc, char **argv)
{
	int c, ap = 0, n, i, fd[16], rc = EOK;
	char b[65536];
	ssize_t k;

	if (cmdhelp(argc, argv, htee))
		return EOK;
	while ((c = getopt(argc, argv, "ah")) != -1)
		switch (c) {
		case 'a': ap = 1; break;
		default: usage(htee);
		}
	n = argc - optind;
	if (n < 1 || n > 16)
		usage(htee);
	for (i = 0; i < n; i++)
		if ((fd[i] = open(argv[optind + i], O_WRONLY | O_CREAT | O_CLOEXEC | (ap ? O_APPEND : O_TRUNC), 0644)) < 0)
			die(EFAIL, "%s: %s", argv[optind + i], strerror(errno));
	while ((k = read(0, b, sizeof b)) != 0) {
		if (k < 0 && errno == EINTR)
			continue;
		if (k < 0)
			die(EFAIL, "read: %s", strerror(errno));
		for (i = 0; i < n; i++)
			if (fd[i] >= 0 && wrall(fd[i], b, k)) {
				warn("%s: %s", argv[optind + i], strerror(errno));
				close(fd[i]);
				fd[i] = -1;
				rc = EFAIL;
			}
		if (wrall(1, b, k))
			die(EFAIL, "write: %s", strerror(errno));
	}
	for (i = 0; i < n; i++)
		if (fd[i] >= 0 && close(fd[i]))
			rc = EFAIL;
	return rc;
}

struct cl {
	int fd;
	uint64_t pos, line;
	char buf[8192];
	int a, b;
};

struct ses {
	char name[64], l[512];
	int n;
};

static const char hserve[] =
	"usage: radscope serve [-b KiB] [-m clients] <socket>\n"
	"offer the stream on standard input to any number of readers on a UNIX socket\n"
	"  -b KiB   history kept in memory and sent to new readers, default 4096; the newest\n"
	"           session record of each source is sent even if it is older\n"
	"  -m n     readers at most, default 16\n"
	"a reader which falls behind by more than the history gets a `lost' record with\n"
	"the number of records it missed; it never delays the input\n";

static void
keep(struct ses *s, int *ns, const char *l, size_t n)
{
	const char *a = memchr(l, '\t', n), *b = a ? memchr(a + 1, '\t', l + n - a - 1) : 0;
	struct ses t;
	int i;

	if (!b || n >= sizeof t.l || l + n - b < 9 || memcmp(b + 1, "session\t", 8) || b - a > (int)sizeof t.name)
		return;
	memset(&t, 0, sizeof t);
	memcpy(t.name, a + 1, b - a - 1);
	memcpy(t.l, l, n);
	t.l[n] = '\n';
	t.n = (int)n + 1;
	for (i = 0; i < *ns && strcmp(s[i].name, t.name); i++)
		;
	if (i < *ns)
		memmove(s + i, s + i + 1, (--*ns - i) * sizeof *s);
	else if (*ns == 8)
		memmove(s, s + 1, --*ns * sizeof *s);
	s[(*ns)++] = t;
}

int
cserve(int argc, char **argv)
{
	static struct lr l;
	struct cl *cl;
	struct pollfd *p;
	int c, ls, i, k, max = 16, eof = 0, busy;
	size_t cap = 4096, n, o, q;
	uint64_t head = 0, tail = 0, hl = 0, tl = 0;
	int64_t dl = 0, lastt = 0;
	char *ring, *s, tb[32];
	static struct rec r;
	static struct ses ses[8];
	int ns = 0;

	if (cmdhelp(argc, argv, hserve))
		return EOK;
	while ((c = getopt(argc, argv, "b:m:h")) != -1)
		switch (c) {
		case 'b': cap = (size_t)inum(optarg); break;
		case 'm': max = (int)inum(optarg); break;
		default: usage(hserve);
		}
	if (optind != argc - 1 || cap < 16 || cap > 1 << 20 || max < 1 || max > 1000)
		usage(hserve);
	cap *= 1024;
	ring = xalloc(cap);
	cl = xalloc(max * sizeof *cl);
	p = xalloc((max + 2) * sizeof *p);
	for (i = 0; i < max; i++)
		cl[i].fd = -1;
	signal(SIGPIPE, SIG_IGN);
	sigs();
	ls = usock(argv[optind], 1);
	if (ls < 0)
		die(EFAIL, "%s: %s", argv[optind], strerror(errno));
	nonblock(ls);
	nonblock(0);
	lrinit(&l, 0, 1);
	while (!quit) {
		for (q = 0; !eof && q < cap / 8; q += n + 1) {
			n = 0;
			k = lrget(&l, &s, &n);
			if (k == -1)
				break;
			if (k == 0) {
				eof = 1;
				dl = mono_us() + 5000000;
				break;
			}
			if (k == -2)
				continue;
			if (rparse(&r, s, n) == 0)
				lastt = r.t;
			while (head + n + 1 - tail > cap) {
				char o1[512];
				for (o = 0; ring[tail % cap] != '\n'; tail++)
					if (o < sizeof o1)
						o1[o++] = ring[tail % cap];
				tail++;
				tl++;
				keep(ses, &ns, o1, o);
			}
			for (o = 0; o < n; o++)
				ring[(head + o) % cap] = s[o];
			ring[(head + n) % cap] = '\n';
			head += n + 1;
			hl++;
		}
		busy = 0;
		for (i = 0; i < max; i++) {
			struct cl *x = &cl[i];
			if (x->fd < 0)
				continue;
			for (;;) {
				if (x->a == x->b) {
					x->a = x->b = 0;
					if (x->pos < tail) {
						x->b = sprintf(x->buf, "%s\tserve\tlost\t%llu\tslow-reader\n", tfmt(tb, lastt), (unsigned long long)(tl - x->line));
						x->pos = tail;
						x->line = tl;
					}
					while (x->pos < head) {
						uint64_t e = x->pos;
						while (ring[e % cap] != '\n')
							e++;
						e++;
						if (x->b + (e - x->pos) > sizeof x->buf)
							break;
						for (; x->pos < e; x->pos++)
							x->buf[x->b++] = ring[x->pos % cap];
						x->line++;
					}
					if (x->a == x->b)
						break;
				}
				k = send(x->fd, x->buf + x->a, x->b - x->a, MSG_NOSIGNAL | MSG_DONTWAIT);
				if (k > 0) {
					x->a += k;
					continue;
				}
				if (errno != EAGAIN && errno != EINTR) {
					close(x->fd);
					x->fd = -1;
				}
				break;
			}
			if (x->fd >= 0 && (x->a < x->b || x->pos < head))
				busy++;
		}
		if (eof && (!busy || mono_us() > dl))
			break;
		p[0].fd = eof ? -1 : 0;
		p[0].events = POLLIN;
		p[1].fd = ls;
		p[1].events = POLLIN;
		for (i = 0; i < max; i++) {
			p[i + 2].fd = cl[i].fd;
			p[i + 2].events = POLLIN | (cl[i].fd >= 0 && cl[i].a < cl[i].b ? POLLOUT : 0);
			p[i + 2].revents = 0;
		}
		p[1].revents = 0;
		poll(p, max + 2, q >= cap / 8 ? 0 : 1000);
		for (i = 0; i < max; i++)
			if (cl[i].fd >= 0 && (p[i + 2].revents & (POLLIN | POLLHUP | POLLERR))) {
				char b[64];
				k = recv(cl[i].fd, b, sizeof b, MSG_DONTWAIT);
				if (k == 0 || (k < 0 && errno != EAGAIN && errno != EINTR)) {
					close(cl[i].fd);
					cl[i].fd = -1;
				}
			}
		if (p[1].revents & POLLIN) {
			int f = accept(ls, 0, 0);
			if (f >= 0) {
				cloexec(f);
				for (i = 0; i < max && cl[i].fd >= 0; i++)
					;
				if (i == max) {
					warn("too many readers");
					close(f);
				} else {
					cl[i].fd = f;
					cl[i].a = cl[i].b = 0;
					for (k = 0; k < ns; k++) {
						memcpy(cl[i].buf + cl[i].b, ses[k].l, ses[k].n);
						cl[i].b += ses[k].n;
					}
					cl[i].pos = tail;
					cl[i].line = tl;
				}
			}
		}
	}
	unlink(argv[optind]);
	for (i = 0; i < max; i++)
		if (cl[i].fd >= 0)
			close(cl[i].fd);
	free(ring);
	free(cl);
	free(p);
	(void)hl;
	return EOK;
}

static const char hsub[] =
	"usage: radscope sub [-w] <socket>\n"
	"read the stream offered by `serve'\n"
	"  -w  wait for the socket to appear, and reconnect when the server goes away;\n"
	"      records already seen are not repeated, and a `lost' record marks the seam\n";

int
csub(int argc, char **argv)
{
	static struct lr l;
	static struct rec r;
	int c, w = 0, fd, k, first = 1;
	int64_t last = NOTIME;
	long same = 0, skip;

	if (cmdhelp(argc, argv, hsub))
		return EOK;
	while ((c = getopt(argc, argv, "wh")) != -1)
		switch (c) {
		case 'w': w = 1; break;
		default: usage(hsub);
		}
	if (optind != argc - 1)
		usage(hsub);
	sigs();
	do {
		fd = usock(argv[optind], 0);
		if (fd < 0) {
			if (!w)
				die(EFAIL, "%s: %s", argv[optind], strerror(errno));
			fflush(stdout);
			msleep(200);
			continue;
		}
		lrinit(&l, fd, 0);
		skip = same;
		k = 0;
		while (!quit && rnext(&l, &r) > 0) {
			if (!first && !k) {
				if (r.t < last)
					continue;
				if (r.t == last && skip > 0) {
					skip--;
					continue;
				}
				k = 1;
				put(last, "sub", "lost", "-\treconnect");
			}
			if (r.t == last)
				same++;
			else
				same = 1;
			last = r.t;
			rput(stdout, &r);
		}
		if (last != NOTIME)
			first = 0;
		close(fd);
	} while (w && !quit);
	return fin();
}
