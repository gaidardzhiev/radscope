/*
 * Copyright (C) 2026 Ivan Gaydardzhiev
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "rs.h"
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>

const char *argv0 = "radscope";
volatile sig_atomic_t quit;

const struct key schema[] = {
	{"session", "id mode driver dev period_us"},
	{"raw", "seq mono_us lat_us req resp st"},
	{"cfg", "name value unit"},
	{"id", "hw sw dev"},
	{"count", "seq n mono_us lat_us"},
	{"devrate", "seq cpm"},
	{"dpc", "n us st from to"},
	{"reset", "old new from to"},
	{"dup", "seq n"},
	{"gap", "t0 t1 reason"},
	{"bat", "volts"},
	{"devtime", "dev off_ms"},
	{"poll", "polls p50_us p99_us max_us missed dup timeouts"},
	{"dlog", "sess devt n"},
	{"dlogend", "st records sessions"},
	{"pulse", "seq tick mono_us ticks age_us"},
	{"pdrop", "n total"},
	{"fix", "lat lon alt sats hdop q clock"},
	{"stat", "n us cpm lo hi conf verdict in"},
	{"sdt", "n us cpm lo hi tau_us model in"},
	{"dose", "usvh lo hi sens st in"},
	{"base", "n us cpm lo hi st in"},
	{"det", "kind s h r0 ratio st in"},
	{"alert", "kind sev text in"},
	{"hb", "up_s recs gaps alerts"},
	{"cell", "row col lat lon size n us days cpm lo hi gp gplo gphi verdict in"},
	{"unloc", "n us reason in"},
	{"label", "key names"},
	{"late", "rec"},
	{"lost", "n reason"},
	{"bad", "n reason"},
	{"disk", "st bytes"},
	{"recover", "bytes"},
	{"diag", "who msg"},
	{"draw", "op a b c d e f"},
	{"note", "text"},
	{0, 0}
};

void
warn(const char *fmt, ...)
{
	va_list ap;

	fprintf(stderr, "radscope %s: ", argv0);
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
}

void
die(int code, const char *fmt, ...)
{
	va_list ap;

	fflush(stdout);
	fprintf(stderr, "radscope %s: ", argv0);
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	exit(code);
}

void
usage(const char *help)
{
	fputs(help, stderr);
	exit(EUSE);
}

int
cmdhelp(int argc, char **argv, const char *help)
{
	if (argc > 1 && (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help"))) {
		fputs(help, stdout);
		return 1;
	}
	return 0;
}

double
num(const char *s)
{
	char *e;
	double v;

	errno = 0;
	v = strtod(s, &e);
	if (e == s || *e || !isfinite(v))
		die(EUSE, "bad number: %s", s);
	return v;
}

int64_t
inum(const char *s)
{
	char *e;
	long long v;

	errno = 0;
	v = strtoll(s, &e, 10);
	if (e == s || *e || errno)
		die(EUSE, "bad integer: %s", s);
	return v;
}

int64_t
now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_REALTIME, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int64_t
mono_us(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

void
msleep(int ms)
{
	if (ms > 0)
		poll(0, 0, ms);
}

char *
tfmt(char *b, int64_t t)
{
	uint64_t u = t < 0 ? -(uint64_t)t : (uint64_t)t;

	sprintf(b, "%s%llu.%03u", t < 0 ? "-" : "", (unsigned long long)(u / 1000), (unsigned)(u % 1000));
	return b;
}

int64_t
tparse(const char *s)
{
	int neg = 0, i;
	int64_t v = 0, ms = 0;

	if (*s == '-') {
		neg = 1;
		s++;
	}
	if (*s < '0' || *s > '9')
		return NOTIME;
	for (; *s >= '0' && *s <= '9'; s++) {
		if (v > 100000000000000LL)
			return NOTIME;
		v = v * 10 + (*s - '0');
	}
	if (*s == '.') {
		s++;
		for (i = 100; *s >= '0' && *s <= '9'; s++) {
			ms += i * (*s - '0');
			i /= 10;
		}
	}
	if (*s)
		return NOTIME;
	v = v * 1000 + ms;
	return neg ? -v : v;
}

static void
onsig(int s)
{
	(void)s;
	quit = 1;
}

void
sigs(void)
{
	struct sigaction sa;

	memset(&sa, 0, sizeof sa);
	sa.sa_handler = onsig;
	sigaction(SIGINT, &sa, 0);
	sigaction(SIGTERM, &sa, 0);
	sigaction(SIGHUP, &sa, 0);
}

int
fin(void)
{
	if (fflush(stdout) || ferror(stdout)) {
		warn("write error: %s", strerror(errno));
		return EFAIL;
	}
	return EOK;
}

void *
xalloc(size_t n)
{
	void *p = calloc(1, n ? n : 1);

	if (!p)
		die(EFAIL, "out of memory (%lu bytes)", (unsigned long)n);
	return p;
}

void
scpy(char *d, const char *s, size_t n)
{
	size_t l = strlen(s);

	if (!n)
		return;
	if (l >= n)
		l = n - 1;
	memmove(d, s, l);
	d[l] = 0;
}

int
okname(const char *s)
{
	if (!*s)
		return 0;
	for (; *s; s++)
		if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || strchr("_.:+-", *s)))
			return 0;
	return 1;
}

int
rparse(struct rec *r, const char *l, size_t n)
{
	char *p;

	if (n && l[n - 1] == '\n')
		n--;
	if (!n || n >= LMAX || memchr(l, 0, n))
		return -1;
	memcpy(r->line, l, n);
	r->line[n] = 0;
	memcpy(r->buf, r->line, n + 1);
	r->len = n;
	r->nf = 0;
	p = r->buf;
	for (;;) {
		if (r->nf == FMAX)
			return -1;
		r->f[r->nf++] = p;
		p = strchr(p, '\t');
		if (!p)
			break;
		*p++ = 0;
	}
	if (r->nf < 3)
		return -1;
	p = strchr(r->f[0], '.');
	if (!p || strlen(p) != 4)
		return -1;
	r->t = tparse(r->f[0]);
	if (r->t == NOTIME || !okname(r->f[1]) || !okname(r->f[2]))
		return -1;
	return 0;
}

int
ridx(const char *key, const char *name)
{
	const struct key *k;
	const char *p;
	size_t n = strlen(name);
	int i;

	for (k = schema; k->name; k++)
		if (!strcmp(k->name, key))
			break;
	if (!k->name)
		return -1;
	for (i = 3, p = k->vals; *p; i++) {
		size_t l = strcspn(p, " ");
		if (l == n && !memcmp(p, name, n))
			return i;
		p += l;
		while (*p == ' ')
			p++;
	}
	return -1;
}

const char *
rget(const struct rec *r, const char *name)
{
	int i = ridx(r->f[2], name);

	return i < 0 || i >= r->nf ? 0 : r->f[i];
}

double
fnum(const char *s)
{
	char *e;
	double v;

	if (!s || !((*s >= '0' && *s <= '9') || *s == '-' || *s == '+' || *s == '.'))
		return NAN;
	v = strtod(s, &e);
	return e == s || *e || !isfinite(v) ? NAN : v;
}

double
rnum(const struct rec *r, int i)
{
	if (i == 0)
		return r->t / 1000.0;
	return i < 0 || i >= r->nf ? NAN : fnum(r->f[i]);
}

double
rval(const struct rec *r, const char *name)
{
	return fnum(rget(r, name));
}

int64_t
rint64(const struct rec *r, const char *name)
{
	const char *s = rget(r, name);
	char *e;
	long long v;

	if (!s || !*s)
		return NOTIME;
	errno = 0;
	v = strtoll(s, &e, 10);
	return e == s || *e || errno ? NOTIME : v;
}

int
riskey(const struct rec *r, const char *key)
{
	return !strcmp(r->f[2], key);
}

void
rput(FILE *f, const struct rec *r)
{
	fwrite(r->line, 1, r->len, f);
	fputc('\n', f);
}

void
put(int64_t t, const char *src, const char *key, const char *fmt, ...)
{
	va_list ap;
	char b[32];

	printf("%s\t%s\t%s", tfmt(b, t), src, key);
	if (*fmt) {
		putchar('\t');
		va_start(ap, fmt);
		vprintf(fmt, ap);
		va_end(ap);
	}
	putchar('\n');
}

size_t
esc(char *d, size_t n, const char *s, size_t l)
{
	size_t i, o = 0;
	unsigned char c;
	char t[8];
	size_t k;

	for (i = 0; i < l; i++) {
		c = s[i];
		if (c == '\t')
			strcpy(t, "\\t");
		else if (c == '\n')
			strcpy(t, "\\n");
		else if (c == '\r')
			strcpy(t, "\\r");
		else if (c == '\\')
			strcpy(t, "\\\\");
		else if (c < 0x20 || c == 0x7f)
			sprintf(t, "\\x%02x", c);
		else {
			t[0] = c;
			t[1] = 0;
		}
		k = strlen(t);
		if (o + k >= n)
			break;
		memcpy(d + o, t, k);
		o += k;
	}
	d[o] = 0;
	return i;
}

static int
hexv(int c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	return -1;
}

size_t
unesc(char *d, size_t n, const char *s)
{
	size_t o = 0;

	while (*s && o + 1 < n) {
		if (*s != '\\') {
			d[o++] = *s++;
			continue;
		}
		if (s[1] == 't')
			d[o++] = '\t';
		else if (s[1] == 'n')
			d[o++] = '\n';
		else if (s[1] == 'r')
			d[o++] = '\r';
		else if (s[1] == '\\')
			d[o++] = '\\';
		else if (s[1] == 'x' && hexv(s[2]) >= 0 && hexv(s[3]) >= 0) {
			d[o++] = hexv(s[2]) * 16 + hexv(s[3]);
			s += 4;
			continue;
		} else {
			d[o++] = *s++;
			continue;
		}
		s += 2;
	}
	d[o] = 0;
	return o;
}

void
lrinit(struct lr *l, int fd, int nb)
{
	memset(l, 0, sizeof *l);
	l->fd = fd;
	l->nb = nb;
}

int
lrget(struct lr *l, char **s, size_t *n)
{
	char *e;
	ssize_t k;
	struct pollfd p;

	for (;;) {
		e = memchr(l->buf + l->a, '\n', l->b - l->a);
		if (e) {
			*s = l->buf + l->a;
			*n = e - *s;
			l->a += *n + 1;
			if (l->skip) {
				l->skip = 0;
				l->bad++;
				return -2;
			}
			if (*n >= LMAX) {
				l->bad++;
				return -2;
			}
			return 1;
		}
		if (l->eof) {
			if (l->a == l->b)
				return 0;
			l->a = l->b = 0;
			l->skip = 0;
			l->bad++;
			return -2;
		}
		if (l->b - l->a >= LMAX) {
			l->skip = 1;
			l->a = l->b = 0;
		}
		if (l->a) {
			memmove(l->buf, l->buf + l->a, l->b - l->a);
			l->b -= l->a;
			l->a = 0;
		}
		if (!l->nb) {
			p.fd = l->fd;
			p.events = POLLIN;
			if (poll(&p, 1, 0) == 0)
				fflush(stdout);
		}
		k = read(l->fd, l->buf + l->b, sizeof l->buf - l->b);
		if (k < 0) {
			if (errno == EINTR) {
				if (quit) {
					l->eof = 1;
					l->a = l->b = 0;
				}
				continue;
			}
			if (errno == EAGAIN || errno == EWOULDBLOCK) {
				if (l->nb)
					return -1;
				p.fd = l->fd;
				p.events = POLLIN;
				poll(&p, 1, 1000);
				continue;
			}
			k = 0;
		}
		if (k == 0)
			l->eof = 1;
		l->b += k;
	}
}

int
rnext(struct lr *l, struct rec *r)
{
	char *s;
	size_t n;
	int k;

	while ((k = lrget(l, &s, &n)) != 0) {
		if (k == -1)
			return -1;
		if (k == 1 && rparse(r, s, n) == 0)
			return 1;
		if (k == 1)
			l->bad++;
		if (l->bad == 1)
			warn("malformed input line, counting");
	}
	if (l->bad > 1)
		warn("%ld malformed input lines", l->bad);
	l->bad = 0;
	return 0;
}

static uint64_t
splitmix(uint64_t *x)
{
	uint64_t z = (*x += 0x9e3779b97f4a7c15ULL);

	z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
	z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
	return z ^ (z >> 31);
}

void
rseed(struct rng *r, uint64_t s)
{
	int i;

	for (i = 0; i < 4; i++)
		r->s[i] = splitmix(&s);
}

static uint64_t
rotl(uint64_t x, int k)
{
	return (x << k) | (x >> (64 - k));
}

uint64_t
rnd(struct rng *r)
{
	uint64_t *s = r->s, x = rotl(s[1] * 5, 7) * 9, t = s[1] << 17;

	s[2] ^= s[0];
	s[3] ^= s[1];
	s[1] ^= s[2];
	s[0] ^= s[3];
	s[2] ^= t;
	s[3] = rotl(s[3], 45);
	return x;
}

double
runi(struct rng *r)
{
	return ((rnd(r) >> 11) + 0.5) / 9007199254740992.0;
}

double
rexp(struct rng *r)
{
	return -log(runi(r));
}

double
rnorm(struct rng *r)
{
	return sqrt(2 * rexp(r)) * cos(6.283185307179586 * runi(r));
}

int64_t
rpois(struct rng *r, double mu)
{
	int64_t k = 0;
	double p, l;

	while (mu > 30) {
		l = exp(-30.0);
		for (p = runi(r); p > l; p *= runi(r))
			k++;
		mu -= 30;
	}
	if (mu <= 0)
		return k;
	l = exp(-mu);
	for (p = runi(r); p > l; p *= runi(r))
		k++;
	return k;
}

int
cloexec(int fd)
{
	return fcntl(fd, F_SETFD, FD_CLOEXEC);
}

int
nonblock(int fd)
{
	int f = fcntl(fd, F_GETFL);

	return f < 0 ? -1 : fcntl(fd, F_SETFL, f | O_NONBLOCK);
}

int
usock(const char *path, int srv)
{
	struct sockaddr_un a;
	struct stat st;
	int s;

	memset(&a, 0, sizeof a);
	a.sun_family = AF_UNIX;
	if (strlen(path) >= sizeof a.sun_path) {
		errno = ENAMETOOLONG;
		return -1;
	}
	strcpy(a.sun_path, path);
	s = socket(AF_UNIX, SOCK_STREAM, 0);
	if (s < 0)
		return -1;
	cloexec(s);
	if (!srv) {
		if (connect(s, (struct sockaddr *)&a, sizeof a) == 0)
			return s;
		close(s);
		return -1;
	}
	if (stat(path, &st) == 0 && S_ISSOCK(st.st_mode)) {
		int c = usock(path, 0);
		if (c >= 0) {
			close(c);
			close(s);
			errno = EADDRINUSE;
			return -1;
		}
		unlink(path);
	}
	if (bind(s, (struct sockaddr *)&a, sizeof a) || chmod(path, 0600) || listen(s, 16)) {
		int e = errno;
		close(s);
		errno = e;
		return -1;
	}
	return s;
}

int
specopen(struct fd *f, const char *spec, int two)
{
	struct stat st;
	int p[2], q[2];

	memset(f, 0, sizeof *f);
	f->fd = f->wfd = -1;
	if (!strcmp(spec, "-")) {
		f->fd = 0;
		return 0;
	}
	if (*spec == '!') {
		if (pipe(p))
			return -1;
		if (two && pipe(q)) {
			close(p[0]);
			close(p[1]);
			return -1;
		}
		fflush(stdout);
		f->pid = fork();
		if (f->pid < 0)
			return -1;
		if (f->pid == 0) {
			setpgid(0, 0);
			signal(SIGPIPE, SIG_DFL);
			signal(SIGINT, SIG_DFL);
			signal(SIGTERM, SIG_DFL);
			signal(SIGHUP, SIG_DFL);
			dup2(p[1], 1);
			if (two)
				dup2(q[0], 0);
			else {
				int n = open("/dev/null", O_RDONLY);
				if (n >= 0)
					dup2(n, 0);
			}
			if (p[0] > 2)
				close(p[0]);
			if (p[1] > 2)
				close(p[1]);
			if (two) {
				close(q[1]);
				if (q[0] > 2)
					close(q[0]);
			}
			execl("/bin/sh", "sh", "-c", spec + 1, (char *)0);
			_exit(127);
		}
		setpgid(f->pid, f->pid);
		close(p[1]);
		f->fd = p[0];
		cloexec(f->fd);
		if (two) {
			close(q[0]);
			f->wfd = q[1];
			cloexec(f->wfd);
		}
		return 0;
	}
	if (stat(spec, &st) == 0 && S_ISSOCK(st.st_mode)) {
		f->fd = usock(spec, 0);
		f->sock = 1;
		return f->fd < 0 ? -1 : 0;
	}
	f->fd = open(spec, O_RDONLY | O_CLOEXEC);
	if (f->fd < 0)
		return -1;
	f->reg = fstat(f->fd, &st) == 0 && S_ISREG(st.st_mode);
	return 0;
}

void
specclose(struct fd *f)
{
	int i, st;

	if (f->fd > 0)
		close(f->fd);
	if (f->wfd > 0)
		close(f->wfd);
	if (f->pid > 0) {
		kill(-f->pid, SIGTERM);
		for (i = 0; i < 50 && waitpid(f->pid, &st, WNOHANG) == 0; i++)
			msleep(10);
		if (i == 50) {
			kill(-f->pid, SIGKILL);
			waitpid(f->pid, &st, 0);
		}
	}
	f->fd = f->wfd = -1;
	f->pid = 0;
}

int
wrall(int fd, const void *b, size_t n)
{
	const char *p = b;
	ssize_t k;

	while (n) {
		k = write(fd, p, n);
		if (k < 0 && errno == EINTR)
			continue;
		if (k < 0)
			return -1;
		p += k;
		n -= k;
	}
	return 0;
}

int
dcalc(uint32_t a, uint32_t b, int64_t us, uint32_t *d)
{
	*d = b - a;
	if ((double)*d > 0.02 * (double)us + 100)
		return DRESET;
	return b < a ? DWRAP : DOK;
}
