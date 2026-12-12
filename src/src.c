/*
 * Copyright (C) 2026 Ivan Gaydardzhiev
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "rs.h"
#include <glob.h>
#include <regex.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>

struct clk {
	int64_t off;
	int64_t m0;
	int init, back;
};

static int64_t
clkms(struct clk *c, int64_t m, const char *src)
{
	int64_t off = now_ms() * 1000 - mono_us(), d, lim;

	if (!c->init) {
		c->init = 1;
		c->off = off;
		c->m0 = m;
	}
	d = off - c->off;
	lim = (m - c->m0) / 2000;
	if (lim < 0)
		lim = 0;
	if (d > 1000000) {
		c->off = off;
		put((m + c->off) / 1000, src, "diag", "clock\thost clock stepped forward by %lld ms", (long long)(d / 1000));
	} else {
		if (d < -1000000 && !c->back) {
			c->back = 1;
			put((m + c->off) / 1000, src, "diag", "clock\thost clock stepped back by %lld ms, times continue from the monotonic clock", (long long)(-d / 1000));
		}
		if (d > -1000)
			c->back = 0;
		c->off += d > lim ? lim : d < -lim ? -lim : d;
	}
	c->m0 = m;
	return (m + c->off) / 1000;
}

struct gc {
	char name[64];
	int have, gone, fails;
	uint32_t n;
	int64_t seq, mono, t;
	int64_t lastseq;
	char dev[96];
	int newdev;
	int64_t period;
	int64_t pm;
	int np;
	double dev_us[64];
	int missed, dup, tmo, polls;
	int dlact, dlhdr, dlt, dln, dlses, dlerr;
	long dlrec, dlbad;
	char tok[256];
	int tokn;
	int ph;
	uint32_t pnow, ptot;
	int64_t pn64;
	int64_t pseq, pprev;
	int pgot;
};

static void
gcinit(struct gc *g, const char *name)
{
	memset(g, 0, sizeof *g);
	scpy(g->name, name, sizeof g->name);
	g->lastseq = -1;
	g->period = 1000000;
}

static int
dcmp(const void *a, const void *b)
{
	double x = *(const double *)a, y = *(const double *)b;

	return (x > y) - (x < y);
}

static void
gcpoll(struct gc *g, int64_t t)
{
	if (!g->polls)
		return;
	qsort(g->dev_us, g->np, sizeof *g->dev_us, dcmp);
	if (g->np)
		put(t, g->name, "poll", "%d\t%.0f\t%.0f\t%.0f\t%d\t%d\t%d", g->polls,
			g->dev_us[g->np / 2], g->dev_us[(g->np * 99) / 100], g->dev_us[g->np - 1], g->missed, g->dup, g->tmo);
	else
		put(t, g->name, "poll", "%d\t-\t-\t-\t%d\t%d\t%d", g->polls, g->missed, g->dup, g->tmo);
	g->np = g->polls = g->missed = g->dup = g->tmo = 0;
}

static void
gccount(struct gc *g, int64_t t, int64_t seq, uint32_t n, int64_t mid, int64_t lat)
{
	uint32_t d;
	int64_t us;
	int k;
	char a[32], b[32];

	put(t, g->name, "count", "%lld\t%lu\t%lld\t%lld", (long long)seq, (unsigned long)n, (long long)mid, (long long)lat);
	us = mid - g->mono;
	if (g->have && us <= 0) {
		put(t, g->name, "dup", "%lld\t%lu", (long long)seq, (unsigned long)n);
		return;
	}
	if (g->have) {
		k = dcalc(g->n, n, us, &d);
		if (g->newdev) {
			put(t, g->name, "gap", "%s\t%s\tdevice-changed", tfmt(a, g->t), tfmt(b, t));
		} else {
			if (g->gone)
				put(t, g->name, "gap", "%s\t%s\tdisconnect", tfmt(a, g->t), tfmt(b, t));
			else if (us > 5 * g->period && us > 5000000 && k != DRESET)
				put(t, g->name, "gap", "%s\t%s\ttimeout", tfmt(a, g->t), tfmt(b, t));
			if (k == DRESET) {
				put(t, g->name, "reset", "%lu\t%lu\t%lld\t%lld", (unsigned long)g->n, (unsigned long)n, (long long)g->seq, (long long)seq);
				if (!g->gone)
					put(t, g->name, "gap", "%s\t%s\treset", tfmt(a, g->t), tfmt(b, t));
			} else
				put(t, g->name, "dpc", "%lu\t%lld\t%s\t%lld\t%lld", (unsigned long)d, (long long)us, k == DWRAP ? "wrap" : "ok", (long long)g->seq, (long long)seq);
		}
	}
	g->have = 1;
	g->gone = g->newdev = 0;
	g->n = n;
	g->seq = seq;
	g->mono = mid;
	g->t = t;
}

static void
gcdlend(struct gc *g, int64_t t, const char *st)
{
	put(t, g->name, "dlogend", "%s\t%ld\t%d", g->dlerr ? "interrupted" : g->dlbad ? "damaged" : st, g->dlrec, g->dlses);
	if (g->dlbad)
		put(t, g->name, "bad", "%ld\tdatalog", g->dlbad);
	g->dlact = 0;
}

static void
gcdltok(struct gc *g, int64_t t)
{
	char *p, *e;
	int i;
	uint32_t v[2] = {0, 0};
	unsigned long u;

	g->tok[g->tokn] = 0;
	if (!g->dlhdr) {
		g->dlhdr = 1;
		g->dlt = g->dln = -1;
		p = g->tok;
		if (!strncmp(p, "OK ", 3))
			p += 3;
		for (i = 0; p; i++) {
			e = strchr(p, ',');
			if (e)
				*e++ = 0;
			if (!strcmp(p, "time"))
				g->dlt = i;
			if (!strcmp(p, "tubePulseCount"))
				g->dln = i;
			p = e;
		}
		g->tokn = 0;
		return;
	}
	if (!g->tokn) {
		g->dlses++;
		return;
	}
	if (!strcmp(g->tok, "ERROR")) {
		g->dlerr = 1;
		g->tokn = 0;
		return;
	}
	p = g->tok;
	for (i = 0; p; i++) {
		e = strchr(p, ',');
		if (e)
			*e++ = 0;
		if (i == g->dlt || i == g->dln) {
			char *q;
			errno = 0;
			u = strtoul(p, &q, 10);
			if (*p < '0' || *p > '9' || *q || errno || u > 0xffffffffUL) {
				v[0] = 0;
				i = -1000;
				break;
			}
			v[i == g->dln] = u;
		}
		p = e;
	}
	if (g->dlt < 0 || g->dln < 0 || i <= g->dlt || i <= g->dln)
		g->dlbad++;
	else {
		g->dlrec++;
		put(t, g->name, "dlog", "%d\t%lu\t%lu", g->dlses, (unsigned long)v[0], (unsigned long)v[1]);
	}
	g->tokn = 0;
}

static void
gcdl(struct gc *g, int64_t t, const char *s, const char *st)
{
	if (!g->dlact) {
		if (strncmp(s, "OK", 2)) {
			if (strcmp(st, "part"))
				put(t, g->name, "dlogend", "%s\t0\t0", !strcmp(st, "error") ? "unsupported" : st);
			return;
		}
		g->dlact = 1;
		g->dlhdr = g->dlses = g->dlerr = g->tokn = 0;
		g->dlrec = g->dlbad = 0;
	}
	for (; *s; s++) {
		if (*s == ';')
			gcdltok(g, t);
		else if (*s != '\r' && *s != '\n') {
			if (g->tokn < (int)sizeof g->tok - 1)
				g->tok[g->tokn++] = *s;
		}
	}
	if (!strcmp(st, "part"))
		return;
	if (g->tokn)
		gcdltok(g, t);
	if (strcmp(st, "ok"))
		g->dlerr = 1;
	gcdlend(g, t, "ok");
}

static int
u32s(const char **p, uint32_t *v)
{
	char *e;
	unsigned long u;

	if (**p < '0' || **p > '9')
		return 0;
	errno = 0;
	u = strtoul(*p, &e, 10);
	if (errno || u > 0xffffffffUL)
		return 0;
	*v = u;
	*p = e;
	return 1;
}

static void
gcpulse(struct gc *g, int64_t t, int64_t mono, const char *s)
{
	uint32_t h[4], k, lost, tick;
	int64_t got = 0, age;
	int i, first = !g->ph;
	const char *p = s;

	g->pgot = 0;
	for (i = 0; i < 4; i++)
		if (!u32s(&p, &h[i]) || (i < 3 && *p++ != ',')) {
			put(t, g->name, "bad", "1\tpulse-header");
			return;
		}
	if (h[0] != 1000000) {
		put(t, g->name, "diag", "pulse\tunsupported tick frequency %lu", (unsigned long)h[0]);
		return;
	}
	if (!first && h[2] - g->ptot > 0x80000000UL)
		first = 1;
	if (first) {
		put(t, g->name, "diag", "pulse\ttimestamp epoch starts");
		g->pn64 = g->pnow = h[1];
		g->pn64 = h[1];
		g->pprev = -1;
	} else
		g->pn64 += (uint32_t)(h[1] - g->pnow);
	g->pnow = h[1];
	while (*p == ';') {
		p++;
		if (!u32s(&p, &tick)) {
			put(t, g->name, "bad", "1\tpulse");
			break;
		}
		lost = 0;
		if (*p == ',') {
			p++;
			if (!u32s(&p, &lost)) {
				put(t, g->name, "bad", "1\tpulse");
				break;
			}
			put(t, g->name, "pdrop", "%lu\t%lu", (unsigned long)lost, (unsigned long)h[3]);
		}
		age = (uint32_t)(h[1] - tick);
		if (g->pn64 - age <= g->pprev) {
			put(t, g->name, "bad", "1\tpulse-order");
			got += 1 + lost;
			continue;
		}
		g->pprev = g->pn64 - age;
		put(t, g->name, "pulse", "%lld\t%lu\t%lld\t%lld\t%lld", (long long)g->pseq++, (unsigned long)tick, (long long)mono, (long long)g->pprev, (long long)age);
		got += 1 + lost;
	}
	if (!first) {
		k = h[2] - g->ptot;
		if (k > got)
			put(t, g->name, "pdrop", "%lu\t-", (unsigned long)(k - got));
	}
	g->pgot = (int)got;
	g->ph = 1;
	g->ptot = h[2];
}

static void
gcfeed(struct gc *g, int64_t t, int64_t seq, int64_t mono, int64_t lat, const char *req, const char *resp, const char *st)
{
	const char *v, *p;
	char b[256], *q, *q2;
	uint32_t n;
	int64_t slots;
	double x, dv;
	int cnt = !strcmp(req, "GET tubePulseCount\r\n"), ok = !strcmp(st, "ok");

	if (seq <= g->lastseq && strcmp(st, "part")) {
		g->dup++;
		put(t, g->name, "dup", "%lld\t-", (long long)seq);
		return;
	}
	if (strcmp(st, "part"))
		g->lastseq = seq;
	if (!strcmp(st, "closed")) {
		g->gone = 1;
		g->pm = 0;
		g->ph = 0;
		if (g->dlact) {
			g->dlerr = 1;
			gcdlend(g, t, "ok");
		}
		return;
	}
	if (!strcmp(st, "open") || !strcmp(st, "stale"))
		return;
	if (cnt) {
		g->polls++;
		if (g->pm) {
			slots = (mono - g->pm + g->period / 2) / g->period;
			if (slots > 1)
				g->missed += slots - 1;
			dv = fabs((double)(mono - g->pm - (slots < 1 ? 1 : slots) * g->period));
			if (g->np < LEN(g->dev_us))
				g->dev_us[g->np++] = dv;
		}
		g->pm = mono;
		if (!ok)
			g->missed++;
	}
	if (!strcmp(st, "timeout"))
		g->tmo++;
	if (!strncmp(req, "GET datalog", 11)) {
		gcdl(g, t, resp, st);
		return;
	}
	if (!strncmp(req, "GET ", 4) && !strcmp(st, "error")) {
		scpy(b, req + 4, sizeof b);
		b[strcspn(b, "\r\n")] = 0;
		put(t, g->name, "cfg", "%s\t-\tunsupported", b);
	}
	if (ok && !strncmp(req, "GET ", 4) && !strncmp(resp, "OK ", 3)) {
		v = resp + 3;
		scpy(b, v, sizeof b);
		b[strcspn(b, "\r\n")] = 0;
		x = fnum(b);
		if (cnt) {
			p = b;
			if (u32s(&p, &n) && !*p)
				gccount(g, t, seq, n, mono + lat / 2, lat);
			else
				put(t, g->name, "bad", "1\ttubePulseCount");
		} else if (!strcmp(req, "GET tubeRate\r\n")) {
			if (isnan(x))
				put(t, g->name, "devrate", "%lld\t-", (long long)seq);
			else
				put(t, g->name, "devrate", "%lld\t%.3f", (long long)seq, x);
		} else if (!strcmp(req, "GET deviceBatteryVoltage\r\n")) {
			if (isnan(x))
				put(t, g->name, "bat", "-");
			else
				put(t, g->name, "bat", "%.3f", x);
		} else if (!strcmp(req, "GET deviceTime\r\n")) {
			p = b;
			if (u32s(&p, &n) && !*p)
				put(t, g->name, "devtime", "%lu\t%lld", (unsigned long)n, (long long)n * 1000 - (long long)t);
			else
				put(t, g->name, "bad", "1\tdeviceTime");
		} else if (!strcmp(req, "GET deviceId\r\n")) {
			char e[3][LMAX / 4];
			if (g->dev[0] && strcmp(g->dev, b))
				g->newdev = 1;
			scpy(g->dev, b, sizeof g->dev);
			q = strchr(b, ';');
			if (q)
				*q++ = 0;
			q2 = q ? strchr(q, ';') : 0;
			if (q2)
				*q2++ = 0;
			esc(e[0], sizeof e[0], b, strlen(b));
			esc(e[1], sizeof e[1], q ? q : "-", strlen(q ? q : "-"));
			esc(e[2], sizeof e[2], q2 ? q2 : "-", strlen(q2 ? q2 : "-"));
			put(t, g->name, "id", "%s\t%s\t%s", e[0], e[1], e[2]);
		} else if (!strcmp(req, "GET pulseLog\r\n"))
			gcpulse(g, t, mono + lat, v);
		else {
			char nm[128], ev[LMAX / 4];
			const char *u = "";
			scpy(nm, req + 4, sizeof nm);
			nm[strcspn(nm, "\r\n")] = 0;
			if (!strcmp(nm, "tubeSensitivity"))
				u = "cpm/(uSv/h)";
			if (!strcmp(nm, "tubeDeadTime"))
				u = "s(bound)";
			if (!strcmp(nm, "tubeDeadTimeCompensation"))
				u = "s";
			if (!strcmp(nm, "tubeTime"))
				u = "s";
			esc(ev, sizeof ev, b, strlen(b));
			put(t, g->name, "cfg", "%s\t%s\t%s", nm, ev, u);
		}
	}
	if (g->polls >= 60)
		gcpoll(g, t);
}

struct port {
	const char *path;
	int fd;
	int baud;
	struct gc g;
	struct clk c;
	int64_t seq;
	int64_t lastt;
	int tmo;
	char sim;
	char resp[2100];
	int rn;
};

static speed_t
speed(int b)
{
	switch (b) {
	case 4800: return B4800;
	case 9600: return B9600;
	case 19200: return B19200;
	case 38400: return B38400;
	case 57600: return B57600;
	case 230400: return B230400;
	}
	return B115200;
}

static void
ttyclose(int fd)
{
#ifdef TIOCNXCL
	ioctl(fd, TIOCNXCL);
#endif
	close(fd);
}

static int
ttyopen(const char *path, int baud)
{
	struct termios t;
	int fd = open(path, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);

	if (fd < 0)
		return -1;
	if (tcgetattr(fd, &t)) {
		close(fd);
		errno = ENOTTY;
		return -1;
	}
	t.c_iflag = 0;
	t.c_oflag = 0;
	t.c_lflag = 0;
	t.c_cflag = CS8 | CREAD | CLOCAL;
	t.c_cc[VMIN] = 1;
	t.c_cc[VTIME] = 0;
	cfsetispeed(&t, speed(baud));
	cfsetospeed(&t, speed(baud));
	if (tcsetattr(fd, TCSANOW, &t)) {
		close(fd);
		return -1;
	}
#ifdef TIOCEXCL
	ioctl(fd, TIOCEXCL);
#endif
	return fd;
}

static void
praw(struct port *p, int64_t mono, int64_t lat, const char *req, const char *resp, int n, const char *st)
{
	char a[LMAX / 4], b[LMAX], c[2100];
	int64_t t = clkms(&p->c, mono + lat / 2, p->g.name);
	int off = 0, k, part = strcmp(st, "part") == 0;

	if (t < p->lastt)
		t = p->lastt;
	p->lastt = t;
	esc(a, sizeof a, req, strlen(req));
	do {
		int m = esc(b, 2700, resp + off, n - off);
		k = off + m < n;
		memcpy(c, resp + off, m);
		c[m] = 0;
		for (; m > 0 && memchr(c, 0, m); )
			*(char *)memchr(c, 0, m) = ' ';
		put(t, p->g.name, "raw", "%lld\t%lld\t%lld\t%s\t%s\t%s", (long long)p->seq, (long long)mono, (long long)lat, a, b, k ? "part" : st);
		gcfeed(&p->g, t, p->seq, mono, lat, req, c, k ? "part" : st);
		off += m;
	} while (off < n);
	if (!part)
		p->seq++;
	fflush(stdout);
}

static void
pclose_(struct port *p, const char *why)
{
	if (p->fd < 0)
		return;
	ttyclose(p->fd);
	p->fd = -1;
	praw(p, mono_us(), 0, "", why, strlen(why), "closed");
}

static int
pread_(struct port *p, char *b, int n, int64_t until)
{
	struct pollfd q;
	ssize_t k;
	int64_t left;

	for (;;) {
		left = until - mono_us();
		if (quit)
			return 0;
		if (left < 0)
			left = 0;
		q.fd = p->fd;
		q.events = POLLIN;
		q.revents = 0;
		k = poll(&q, 1, (int)((left + 999) / 1000));
		if (k < 0 && errno == EINTR)
			continue;
		if (k == 0)
			return 0;
		k = read(p->fd, b, n);
		if (k > 0)
			return k;
		if (k < 0 && (errno == EAGAIN || errno == EINTR)) {
			if (left == 0)
				return 0;
			if (q.revents & (POLLHUP | POLLERR))
				return -1;
			continue;
		}
		return -1;
	}
}

static int
pdrain(struct port *p, int ms)
{
	char b[1024];
	int k, tot = 0;

	while ((k = pread_(p, b, sizeof b, mono_us() + ms * 1000)) > 0) {
		praw(p, mono_us(), 0, "", b, k, "stale");
		tot += k;
		if (tot > 1 << 20)
			break;
	}
	return k < 0 ? -1 : tot;
}

static int
okresp(const char *s, int n)
{
	int i;

	if (n < 2 || s[n - 1] != '\n' || s[n - 2] != '\r')
		return 0;
	for (i = 0; i < n - 2; i++)
		if ((unsigned char)s[i] < 0x20 || (unsigned char)s[i] == 0x7f)
			return 0;
	n -= 2;
	return (n == 5 && !memcmp(s, "ERROR", 5)) || (n == 2 && !memcmp(s, "OK", 2)) || (n > 3 && !memcmp(s, "OK ", 3));
}

static int
typeok(const char *cmd, const char *s)
{
	static const char *ints[] = {"tubePulseCount", "deviceTime", "tubeTime", 0};
	static const char *reals[] = {"tubeRate", "tubeSensitivity", "tubeDeadTime", "tubeDeadTimeCompensation", "deviceBatteryVoltage", 0};
	int i, d, p;

	if (strncmp(s, "OK ", 3) || strncmp(cmd, "GET ", 4))
		return 1;
	s += 3;
	for (d = p = 0; s[d] && s[d] != '\r'; d++) {
		p += s[d] == '.';
		if (s[d] != '.' && (s[d] < '0' || s[d] > '9'))
			p = 9;
	}
	for (i = 0; ints[i]; i++)
		if (!strcmp(cmd + 4, ints[i]))
			return p == 0;
	for (i = 0; reals[i]; i++)
		if (!strcmp(cmd + 4, reals[i]))
			return p == 1;
	return 1;
}

enum { XOK, XERR, XTMO, XBAD, XGONE };
static const char *xst[] = {"ok", "error", "timeout", "corrupt"};

static int
xfer(struct port *p, const char *cmd, int big)
{
	char req[128];
	int64_t t0, end;
	int k, r, first = 1, sum = 0;
	char c;

	snprintf(req, sizeof req, "%s\r\n", cmd);
	if (pdrain(p, 0) < 0)
		return XGONE;
	t0 = mono_us();
	end = t0 + p->tmo * 1000LL;
	k = write(p->fd, req, strlen(req));
	if (k != (int)strlen(req))
		return XGONE;
	p->rn = 0;
	r = XTMO;
	for (;;) {
		k = pread_(p, &c, 1, end);
		if (k < 0)
			return XGONE;
		if (k == 0)
			break;
		p->resp[p->rn++] = c;
		sum++;
		if (big)
			end = mono_us() + 3 * p->tmo * 1000LL;
		if (c == '\n') {
			p->resp[p->rn] = 0;
			if (big && !first)
				r = p->rn >= 2 && p->resp[p->rn - 2] == '\r' ? XOK : XBAD;
			else
				r = okresp(p->resp, p->rn) && typeok(cmd, p->resp) ? (p->resp[0] == 'E' ? XERR : XOK) : XBAD;
			break;
		}
		if (p->rn >= 2048) {
			if (!big) {
				r = XBAD;
				break;
			}
			praw(p, t0, mono_us() - t0, req, p->resp, p->rn, "part");
			p->rn = 0;
			first = 0;
		}
		if (sum > 1 << 27) {
			r = XBAD;
			break;
		}
	}
	p->resp[p->rn] = 0;
	praw(p, t0, mono_us() - t0, req, p->resp, p->rn, xst[r]);
	return r;
}

static int
resync(struct port *p)
{
	char b[512];
	int n = 0, k, i, semi;
	int64_t end, t0;
	const char *req = "GET deviceId\r\n";

	if (pdrain(p, 100) < 0)
		return XGONE;
	t0 = mono_us();
	if (write(p->fd, req, strlen(req)) != (int)strlen(req))
		return XGONE;
	end = t0 + p->tmo * 2000LL;
	while (n < (int)sizeof b - 1) {
		k = pread_(p, b + n, 1, end);
		if (k < 0)
			return XGONE;
		if (k == 0)
			break;
		if (b[n++] != '\n')
			continue;
		for (i = semi = 0; i < n; i++)
			semi += b[i] == ';';
		b[n] = 0;
		if (semi == 2 && okresp(b, n)) {
			praw(p, t0, mono_us() - t0, req, b, n, "ok");
			return XOK;
		}
		praw(p, mono_us(), 0, "", b, n, "stale");
		n = 0;
	}
	praw(p, t0, mono_us() - t0, req, b, n, "timeout");
	return XTMO;
}

static int
popen_(struct port *p, int loud)
{
	p->fd = ttyopen(p->path, p->baud);
	if (p->fd < 0) {
		if (loud)
			warn("%s: %s", p->path, strerror(errno));
		return -1;
	}
	if (pdrain(p, 100) < 0) {
		close(p->fd);
		p->fd = -1;
		return -1;
	}
	return 0;
}

static const char *props[] = {
	"tubeType", "tubeSensitivity", "tubeDeadTime", "tubeDeadTimeCompensation",
	"tubeTime", "deviceTimeZone", "deviceTime", "deviceBatteryVoltage", 0
};
static const char *slow[] = {"deviceBatteryVoltage", "deviceTime", "tubeDeadTime", "tubeSensitivity", "tubeDeadTimeCompensation", 0};

static void
session(int64_t t, const char *name, const char *mode, const char *drv, const char *dev, int64_t per, uint64_t id)
{
	char e[512];

	esc(e, sizeof e, dev, strlen(dev));
	put(t, name, "session", "%016llx\t%s\t%s\t%s\t%lld", (unsigned long long)id, mode, drv, e, (long long)per);
}

static uint64_t
entropy(void)
{
	uint64_t v = 0;
	int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);

	if (fd >= 0) {
		if (read(fd, &v, sizeof v) != sizeof v)
			v = 0;
		close(fd);
	}
	return v ? v : (uint64_t)mono_us() ^ ((uint64_t)getpid() << 40);
}

static const char hgc03[] =
	"usage: radscope src gc03 [-n name] [-w ms] [-T secs] [-o] <tty> [secs]\n"
	"       radscope src gc03 -p [-n name] <tty> [secs]\n"
	"       radscope src gc03 -d [-s start] [-e end] [-m max] <tty>\n"
	"poll a Rad Pro device; read-only, no setting of the device is ever changed\n"
	"  secs     poll period, default 1 (0.25 with -p)\n"
	"  -p       pulse timestamps, needs the experimental firmware in firmware/\n"
	"  -d       download the data log and exit\n"
	"  -w ms    response timeout, default 1000\n"
	"  -T secs  stop after this time\n"
	"  -o       exit 1 when the device disappears instead of reconnecting\n";

static int
gdo(struct port *p, const char *cmd, int big)
{
	int r = xfer(p, cmd, big);

	if (r == XTMO || r == XBAD) {
		int k = resync(p);
		if (k == XGONE)
			return XGONE;
	}
	return r;
}

static int
srcgc03(int argc, char **argv)
{
	static struct port p;
	const char *name = "gc03";
	int c, pul = 0, dl = 0, once = 0, i, r = XOK, si = 0, fails = 0;
	double per = 0, T = 0;
	char cmd[128], prop[96];
	int64_t s = 0, e = 4294967295LL, m = 4294967295LL, t0, next, us, k, nslow, opened;
	const char *mode = "live";

	memset(&p, 0, sizeof p);
	p.tmo = 1000;
	p.baud = 115200;
	while ((c = getopt(argc, argv, "n:w:T:ops:e:m:dh")) != -1)
		switch (c) {
		case 'n': name = optarg; break;
		case 'w': p.tmo = (int)inum(optarg); break;
		case 'T': T = num(optarg); break;
		case 'o': once = 1; break;
		case 'p': pul = 1; break;
		case 'd': dl = 1; break;
		case 's': s = inum(optarg); break;
		case 'e': e = inum(optarg); break;
		case 'm': m = inum(optarg); break;
		default: usage(hgc03);
		}
	if (optind >= argc || !okname(name) || p.tmo < 1)
		usage(hgc03);
	p.path = argv[optind];
	if (optind + 1 < argc)
		per = num(argv[optind + 1]);
	if (per <= 0)
		per = pul ? 0.25 : 1;
	if (per < 0.005)
		die(EUSE, "period too short");
	us = llround(per * 1e6);
	gcinit(&p.g, name);
	p.g.period = us;
	signal(SIGPIPE, SIG_DFL);
	if (popen_(&p, 1))
		return EFAIL;
	t0 = mono_us();
	p.lastt = NOTIME;
	{
		int64_t q0 = mono_us(), lat;
		char b[256];
		int n = 0, got = 0;
		const char *req = "GET deviceId\r\n";
		if (write(p.fd, req, strlen(req)) != (int)strlen(req))
			die(EFAIL, "%s: cannot write", p.path);
		while (n < (int)sizeof b - 1 && pread_(&p, b + n, 1, q0 + p.tmo * 1000LL) == 1)
			if (b[n++] == '\n') {
				got = 1;
				break;
			}
		b[n] = 0;
		lat = mono_us() - q0;
		if (strstr(b, "simulator"))
			mode = "sim";
		session(clkms(&p.c, q0, name), name, mode, dl ? "gc03-datalog" : pul ? "gc03-pulse" : "gc03", p.path, us, entropy());
		praw(&p, q0, lat, req, b, n, got ? (okresp(b, n) ? (b[0] == 'E' ? "error" : "ok") : "corrupt") : "timeout");
		if (!got || !okresp(b, n))
			resync(&p);
	}
	opened = 1;
	if (dl) {
		gdo(&p, "GET deviceTime", 0);
		snprintf(cmd, sizeof cmd, "GET datalog %lld %lld %lld", (long long)s, (long long)e, (long long)m);
		r = xfer(&p, cmd, 1);
		if (r == XGONE) {
			pclose_(&p, "lost");
			fin();
			return EFAIL;
		}
		gdo(&p, "GET deviceTime", 0);
		ttyclose(p.fd);
		fin();
		return r == XOK && !p.g.dlerr && !p.g.dlbad ? EOK : EFAIL;
	}
	while (!quit) {
		if (p.fd < 0) {
			if (once) {
				fin();
				return EFAIL;
			}
			for (k = 0; !quit && popen_(&p, 0); k++) {
				if (T > 0 && mono_us() - t0 > T * 1e6)
					quit = 1;
				msleep(k < 10 ? 100 : 1000);
			}
			if (quit)
				break;
			praw(&p, mono_us(), 0, "", p.path, strlen(p.path), "open");
			if (gdo(&p, "GET deviceId", 0) == XGONE) {
				pclose_(&p, "lost");
				msleep(200);
				continue;
			}
			opened = 1;
		}
		if (opened) {
			opened = 0;
			for (i = 0; props[i] && r != XGONE; i++) {
				snprintf(prop, sizeof prop, "GET %s", props[i]);
				r = gdo(&p, prop, 0);
			}
			if (pul && r != XGONE) {
				r = gdo(&p, "GET pulseLog", 0);
				if (r == XERR)
					die(EFAIL, "the device has no pulseLog command; it runs the original firmware");
			}
		}
		if (r == XGONE) {
			pclose_(&p, "lost");
			r = XOK;
			continue;
		}
		next = mono_us();
		nslow = next + 10000000;
		for (k = 0; !quit; k++) {
			while (!quit && mono_us() < next) {
				int64_t left = next - mono_us();
				struct timespec ts;
				if (left > 20000)
					left = left - 10000 > 200000 ? 200000 : left - 10000;
				ts.tv_sec = 0;
				ts.tv_nsec = left > 0 ? left * 1000 : 0;
				nanosleep(&ts, 0);
			}
			if (quit || (T > 0 && mono_us() - t0 > T * 1e6)) {
				quit = 1;
				break;
			}
			r = XOK;
			for (i = 0; pul && i < 8 && r == XOK; i++) {
				r = gdo(&p, "GET pulseLog", 0);
				if (p.g.pgot < 128)
					break;
			}
			if (r != XGONE)
				r = gdo(&p, "GET tubePulseCount", 0);
			if (r == XERR && ++fails > 3)
				die(EFAIL, "the device does not answer tubePulseCount; cannot acquire");
			if (r == XOK)
				fails = 0;
			if (r != XGONE && !pul)
				r = gdo(&p, "GET tubeRate", 0);
			if (r != XGONE && mono_us() > nslow) {
				nslow = mono_us() + 12000000;
				snprintf(prop, sizeof prop, "GET %s", slow[si++]);
				r = gdo(&p, prop, 0);
				if (!slow[si])
					si = 0;
			}
			if (r == XGONE)
				break;
			next += us;
			if (next < mono_us())
				next += (mono_us() - next) / us * us + us;
		}
		if (r == XGONE) {
			pclose_(&p, "lost");
			r = XOK;
		}
	}
	if (p.fd >= 0)
		ttyclose(p.fd);
	gcpoll(&p.g, p.lastt);
	return fin();
}

static const char hderive[] =
	"usage: radscope derive < archive\n"
	"recompute every record derived from raw gc03 exchanges with the code the\n"
	"driver uses; on an archive of `src gc03` the output equals the input\n";

int
cderive(int argc, char **argv)
{
	static struct lr l;
	static struct rec r;
	static struct gc g[8];
	char rq[LMAX], rs[LMAX];
	int n = 0, i;
	const char *d;

	if (cmdhelp(argc, argv, hderive))
		return EOK;
	if (argc > 1)
		usage(hderive);
	lrinit(&l, 0, 0);
	while (rnext(&l, &r) > 0) {
		for (i = 0; i < n && strcmp(g[i].name, r.f[1]); i++)
			;
		if (riskey(&r, "session")) {
			if (i == n) {
				if (n == LEN(g))
					die(EFAIL, "more than %d sources", LEN(g));
				n++;
			} else
				gcpoll(&g[i], g[i].t);
			d = rget(&r, "driver");
			gcinit(&g[i], r.f[1]);
			if (rint64(&r, "period_us") > 0)
				g[i].period = rint64(&r, "period_us");
			g[i].t = r.t;
			rput(stdout, &r);
			if (d && strncmp(d, "gc03", 4))
				g[i].name[0] = 0;
			continue;
		}
		if (riskey(&r, "diag") && r.nf > 3 && !strcmp(r.f[3], "clock")) {
			rput(stdout, &r);
			continue;
		}
		if (!riskey(&r, "raw") || i == n || r.nf < 9)
			continue;
		rput(stdout, &r);
		unesc(rq, sizeof rq, r.f[6]);
		unesc(rs, sizeof rs, r.f[7]);
		gcfeed(&g[i], r.t, rint64(&r, "seq"), rint64(&r, "mono_us"), rint64(&r, "lat_us"), rq, rs, r.f[8]);
		if (!g[i].have)
			g[i].t = r.t;
	}
	for (i = 0; i < n; i++)
		if (g[i].name[0] && g[i].polls)
			gcpoll(&g[i], r.t);
	return fin();
}

struct gps {
	char name[64];
	int date;
	int64_t day;
	double hdop;
	int sats, valid;
	int64_t lastt;
	long bad, good;
	int useg;
	char pps[64];
};

static int64_t
days(int y, int m, int d)
{
	int64_t era, yoe, doy, doe;

	y -= m <= 2;
	era = (y >= 0 ? y : y - 399) / 400;
	yoe = y - era * 400;
	doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
	doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return era * 146097 + doe - 719468;
}

static int
dig(const char *s, int n)
{
	int v = 0;

	while (n--) {
		if (*s < '0' || *s > '9')
			return -1;
		v = v * 10 + *s++ - '0';
	}
	return v;
}

static double
nmea_deg(const char *v, const char *h, int lat)
{
	int d = dig(v, lat ? 2 : 3);
	double m = fnum(v + (d < 0 ? 0 : lat ? 2 : 3)), r;

	if (d < 0 || isnan(m) || m < 0 || m >= 60 || !*h || h[1])
		return NAN;
	r = d + m / 60;
	if (r > (lat ? 90 : 180))
		return NAN;
	if (*h == (lat ? 'S' : 'W'))
		return -r;
	return *h == (lat ? 'N' : 'E') ? r : NAN;
}

static int64_t
nmea_tod(const char *v)
{
	int h = dig(v, 2), m, s;
	double f = 0;

	if (h < 0 || (m = dig(v + 2, 2)) < 0 || (s = dig(v + 4, 2)) < 0 || h > 23 || m > 59 || s > 60)
		return -1;
	if (v[6] == '.')
		f = fnum(v + 6);
	if (isnan(f))
		return -1;
	return (h * 3600 + m * 60 + s) * 1000LL + (int64_t)(f * 1000 + 0.5);
}

static int
nmea_ok(const char *s, int n)
{
	int i;
	unsigned c = 0, x;

	if (n < 9 || s[0] != '$' || s[n - 3] != '*')
		return 0;
	for (i = 1; i < n - 3; i++)
		c ^= (unsigned char)s[i];
	if (sscanf(s + n - 2, "%2x", &x) != 1)
		return 0;
	return x == c;
}

static int64_t
ppsoff(const char *path, int64_t t, int64_t gt)
{
	char b[128];
	int fd = open(path, O_RDONLY | O_CLOEXEC), n;
	long long s, ns;
	int64_t e;

	if (fd < 0)
		return NOTIME;
	n = read(fd, b, sizeof b - 1);
	close(fd);
	if (n <= 0)
		return NOTIME;
	b[n] = 0;
	if (sscanf(b, "%lld.%9lld", &s, &ns) != 2)
		return NOTIME;
	e = s * 1000 + ns / 1000000;
	if (t - e < 0 || t - e > 1100)
		return NOTIME;
	return gt / 1000 * 1000 - e;
}

static void
gpsline(struct gps *g, const char *s, int n, int64_t t, int live)
{
	char b[128], *f[32], *p, e[256];
	int k = 0, q;
	double la, lo, alt, hd;
	int64_t tod, gt = NOTIME, off, rt;
	char as[32], ss[16], hs[16];
	const char *ck = "host";

	while (n && (s[n - 1] == '\r' || s[n - 1] == '\n'))
		n--;
	if (!n)
		return;
	if (n > 100 || !nmea_ok(s, n)) {
		g->bad++;
		esc(e, 200, s, n > 100 ? 100 : n);
		put(t > g->lastt ? t : g->lastt, g->name, "bad", "1\tnmea %s", e);
		return;
	}
	memcpy(b, s, n - 3);
	b[n - 3] = 0;
	for (p = b; k < 32 && p; ) {
		f[k++] = p;
		p = strchr(p, ',');
		if (p)
			*p++ = 0;
	}
	if (strlen(f[0]) != 6)
		return;
	p = f[0] + 3;
	if (!strcmp(p, "RMC") && k >= 10) {
		int d = dig(f[9], 2), m = -1, y = -1;
		if (d > 0 && strlen(f[9]) == 6) {
			m = dig(f[9] + 2, 2);
			y = dig(f[9] + 4, 2);
		}
		g->valid = f[2][0] == 'A';
		if (m >= 1 && m <= 12 && y >= 0 && d <= 31 && g->valid) {
			g->day = days(y < 80 ? 2000 + y : 1900 + y, m, d);
			g->date = 1;
		}
		return;
	}
	if (!strcmp(p, "GSA") && k >= 17) {
		g->hdop = fnum(f[16]);
		return;
	}
	if (strcmp(p, "GGA") || k < 10)
		return;
	g->good++;
	q = dig(f[6], 1);
	la = nmea_deg(f[2], f[3], 1);
	lo = nmea_deg(f[4], f[5], 0);
	alt = fnum(f[9]);
	hd = fnum(f[8]);
	if (isnan(hd))
		hd = g->hdop;
	tod = nmea_tod(f[1]);
	if (g->date && tod >= 0) {
		gt = g->day * 86400000LL + tod;
		if (gt < g->lastt - 43200000LL)
			gt += 86400000LL;
	}
	rt = t;
	if ((g->useg || !live) && gt != NOTIME) {
		rt = gt;
		ck = "gps";
	} else if (live && gt != NOTIME && g->pps[0]) {
		off = ppsoff(g->pps, t, gt);
		if (off != NOTIME && off > -500 && off < 500) {
			rt = t + off;
			ck = "pps";
		}
	}
	if (rt < g->lastt)
		rt = g->lastt;
	g->lastt = rt;
	if (q <= 0 || isnan(la) || isnan(lo)) {
		put(rt, g->name, "fix", "-\t-\t-\t%s\t-\t0\t%s", *f[7] ? f[7] : "-", ck);
		return;
	}
	snprintf(as, sizeof as, isnan(alt) ? "-" : "%.1f", alt);
	snprintf(hs, sizeof hs, isnan(hd) ? "-" : "%.1f", hd);
	if (isnan(fnum(f[7])))
		strcpy(ss, "-");
	else
		snprintf(ss, sizeof ss, "%d", (int)fnum(f[7]));
	put(rt, g->name, "fix", "%.7f\t%.7f\t%s\t%s\t%s\t%d\t%s", la, lo, as, ss, hs, q, ck);
	if (live && gt != NOTIME && g->good % 60 == 1)
		put(rt, g->name, "cfg", "gpsOffset\t%lld\tms", (long long)(gt - t));
}

static const char hgps[] =
	"usage: radscope src gps [-n name] [-b baud] [-g] [-P ppsfile] [-R] <tty | file | ->\n"
	"NMEA 0183 positions (GGA, RMC, GSA; checksums required) as fix records\n"
	"  -b baud  default 9600\n"
	"  -g       stamp records with GPS time instead of host time\n"
	"  -P file  PPS assert file, default /sys/class/pps/pps0/assert if present\n"
	"  -R       do not write raw sentences\n"
	"the last value of a fix names the clock: host, gps or pps\n";

static int
srcgps(int argc, char **argv)
{
	struct gps g;
	const char *path;
	static struct lr l;
	struct clk ck;
	int c, baud = 9600, live, raw = 1, k, fd;
	char *s, e[LMAX];
	size_t n;
	int64_t t = 0, last = 0, seq = 0;
	char a[32], b[32];

	memset(&g, 0, sizeof g);
	memset(&ck, 0, sizeof ck);
	strcpy(g.name, "gps");
	strcpy(g.pps, "/sys/class/pps/pps0/assert");
	g.hdop = NAN;
	g.lastt = NOTIME / 2;
	while ((c = getopt(argc, argv, "n:b:gP:Rh")) != -1)
		switch (c) {
		case 'n': scpy(g.name, optarg, sizeof g.name); break;
		case 'b': baud = (int)inum(optarg); break;
		case 'g': g.useg = 1; break;
		case 'P': scpy(g.pps, optarg, sizeof g.pps); break;
		case 'R': raw = 0; break;
		default: usage(hgps);
		}
	if (optind >= argc || !okname(g.name))
		usage(hgps);
	if (access(g.pps, R_OK))
		g.pps[0] = 0;
	path = argv[optind];
	for (;;) {
		live = 1;
		fd = strcmp(path, "-") ? ttyopen(path, baud) : 0;
		if (fd < 0 && errno == ENOTTY) {
			fd = open(path, O_RDONLY | O_CLOEXEC);
			live = 0;
		}
		if (!strcmp(path, "-"))
			live = 0;
		else if (!live && fd >= 0 && !last) {
			struct gps h = g;
			lrinit(&l, fd, 0);
			while (!h.date && (k = lrget(&l, &s, &n)) != 0)
				if (k == 1 && n > 12 && n < 100 && !memcmp(s + 3, "RMC", 3)) {
					gpsline(&h, s, n, 0, 0);
					if (h.date && nmea_tod(s + 7) >= 0)
						g.lastt = h.day * 86400000LL + nmea_tod(s + 7);
				}
			lseek(fd, 0, SEEK_SET);
		}
		if (fd < 0) {
			if (!last)
				die(EFAIL, "%s: %s", path, strerror(errno));
			if (quit)
				break;
			msleep(1000);
			continue;
		}
		if (!last)
			session(live ? now_ms() : g.lastt > 0 ? g.lastt : 0, g.name, "live", "gps", path, 1000000, entropy());
		lrinit(&l, fd, live);
		while (!quit) {
			k = lrget(&l, &s, &n);
			if (k == 0)
				break;
			if (k == -1) {
				struct pollfd p;
				fflush(stdout);
				p.fd = fd;
				p.events = POLLIN;
				p.revents = 0;
				poll(&p, 1, 1000);
				if (p.revents & (POLLHUP | POLLERR))
					break;
				l.eof = 0;
				continue;
			}
			if (k == -2) {
				put(g.lastt > 0 ? g.lastt : 0, g.name, "bad", "1\tnmea-length");
				continue;
			}
			t = live ? clkms(&ck, mono_us(), g.name) : g.lastt > 0 ? g.lastt : 0;
			if (g.lastt < 0)
				g.lastt = 0;
			if (last < 0) {
				put(t, g.name, "gap", "%s\t%s\tdisconnect", tfmt(a, -last), tfmt(b, t));
			}
			last = t ? t : 1;
			if (raw) {
				esc(e, 2700, s, n);
				put(t > g.lastt ? t : g.lastt, g.name, "raw", "%lld\t%lld\t0\t\t%s\tok", (long long)seq++, (long long)(live ? mono_us() : 0), e);
			}
			gpsline(&g, s, n, t, live);
		}
		if (fd > 0)
			live ? ttyclose(fd) : (void)close(fd);
		if (!live || quit)
			break;
		last = -last;
		msleep(500);
	}
	return fin();
}

static int64_t
isotime(const char *s)
{
	int y = dig(s, 4), m, d, h, mi, se, n;
	int64_t t;
	double f = 0;
	char *e;

	if (strlen(s) < 19 || y < 0 || s[4] != '-' || s[7] != '-' || (s[10] != 'T' && s[10] != ' ') || s[13] != ':' || s[16] != ':')
		return NOTIME;
	m = dig(s + 5, 2);
	d = dig(s + 8, 2);
	h = dig(s + 11, 2);
	mi = dig(s + 14, 2);
	se = dig(s + 17, 2);
	if (m < 1 || m > 12 || d < 1 || d > 31 || h < 0 || h > 24 || mi < 0 || mi > 59 || se < 0 || se > 60)
		return NOTIME;
	t = (days(y, m, d) * 86400 + h * 3600 + mi * 60 + se) * 1000;
	s += 19;
	if (*s == '.' || *s == ',') {
		f = strtod(s, &e);
		if (*s == ',')
			for (e = (char *)s + 1; *e >= '0' && *e <= '9'; e++)
				;
		t += (int64_t)(f * 1000 + 0.5);
		s = e;
	}
	if (*s == '+' || *s == '-') {
		n = dig(s + 1, 2);
		if (n < 0)
			return NOTIME;
		mi = s[3] == ':' ? dig(s + 4, 2) : dig(s + 3, 2);
		if (mi < 0)
			mi = 0;
		t -= (*s == '-' ? -1 : 1) * (n * 60 + mi) * 60000LL;
		return t;
	}
	return !*s || !strcmp(s, "Z") ? t : NOTIME;
}

static const char hgpx[] =
	"usage: radscope src gpx [-n name] [-o secs] <file | ->\n"
	"import the time-stamped points of a GPX track as fix records\n"
	"  -o secs  add to every time, to align the clock of the other device\n";

static int
attr(const char *tag, const char *a, char *o, size_t n)
{
	const char *p = tag, *e;
	size_t l = strlen(a);
	char q;

	while ((p = strstr(p, a))) {
		if (p > tag && (p[-1] == ' ' || p[-1] == '\t' || p[-1] == '\n' || p[-1] == '\r') && p[l] == '=' && (p[l + 1] == '"' || p[l + 1] == '\'')) {
			q = p[l + 1];
			p += l + 2;
			e = strchr(p, q);
			if (!e || (size_t)(e - p) >= n)
				return 0;
			memcpy(o, p, e - p);
			o[e - p] = 0;
			return 1;
		}
		p += l;
	}
	return 0;
}

static int
srcgpx(int argc, char **argv)
{
	const char *name = "gpx";
	FILE *f = stdin;
	char tag[1024], txt[256], la[32], lo[32], ele[32], tm[64], hd[32], sat[32], a[32], b[32];
	int c, nt = 0, nx = 0, in = 0, pt = 0, seg = 0;
	double off = 0, x, y;
	int64_t t, last = NOTIME;
	long bad = 0, n = 0;
	char as[32], hs[32], ss[32];

	while ((c = getopt(argc, argv, "n:o:h")) != -1)
		switch (c) {
		case 'n': name = optarg; break;
		case 'o': off = num(optarg); break;
		default: usage(hgpx);
		}
	if (optind >= argc || !okname(name))
		usage(hgpx);
	if (strcmp(argv[optind], "-") && !(f = fopen(argv[optind], "r")))
		die(EFAIL, "%s: %s", argv[optind], strerror(errno));
	txt[0] = la[0] = lo[0] = ele[0] = tm[0] = hd[0] = sat[0] = 0;
	while ((c = getc(f)) != EOF) {
		if (c == 0)
			continue;
		if (!in) {
			if (c == '<') {
				in = 1;
				nt = 0;
			} else if (nx < (int)sizeof txt - 1) {
				if (nx || (c != ' ' && c != '\n' && c != '\t' && c != '\r'))
					txt[nx++] = c;
				txt[nx] = 0;
			}
			continue;
		}
		if (nt >= 3 && !strncmp(tag, "!--", 3)) {
			if (c == '>' && nt >= 5 && tag[nt - 1] == '-' && tag[nt - 2] == '-') {
				in = nx = nt = 0;
				txt[0] = 0;
				continue;
			}
			if (nt == 7) {
				tag[5] = tag[6];
				nt = 6;
			}
			tag[nt++] = c;
			continue;
		}
		if (c != '>') {
			if (nt < (int)sizeof tag - 1)
				tag[nt++] = c;
			continue;
		}
		tag[nt] = 0;
		in = 0;
		while (nx && (txt[nx - 1] == ' ' || txt[nx - 1] == '\n' || txt[nx - 1] == '\r' || txt[nx - 1] == '\t'))
			txt[--nx] = 0;
		if (!strncmp(tag, "trkseg", 6))
			seg = 1;
		else if (!strncmp(tag, "trkpt", 5)) {
			pt = 1;
			ele[0] = tm[0] = hd[0] = sat[0] = 0;
			if (!attr(tag, "lat", la, sizeof la) || !attr(tag, "lon", lo, sizeof lo))
				la[0] = lo[0] = 0;
		} else if (pt && !strcmp(tag, "/ele"))
			scpy(ele, txt, sizeof ele);
		else if (pt && !strcmp(tag, "/time"))
			scpy(tm, txt, sizeof tm);
		else if (pt && !strcmp(tag, "/hdop"))
			scpy(hd, txt, sizeof hd);
		else if (pt && !strcmp(tag, "/sat"))
			scpy(sat, txt, sizeof sat);
		if (!strcmp(tag, "/trkpt") || (!strncmp(tag, "trkpt", 5) && nt && tag[nt - 1] == '/')) {
			pt = 0;
			x = fnum(la);
			y = fnum(lo);
			t = isotime(tm);
			if (isnan(x) || isnan(y) || fabs(x) > 90 || fabs(y) > 180 || t == NOTIME)
				bad++;
			else {
				t += llround(off * 1000);
				if (last != NOTIME && t < last)
					bad++;
				else {
					if (!n)
						session(t, name, "live", "gpx", argv[optind], 0, (uint64_t)t);
					else if (seg)
						put(t, name, "gap", "%s\t%s\ttrack-segment", tfmt(a, last), tfmt(b, t));
					seg = 0;
					snprintf(as, sizeof as, isnan(fnum(ele)) ? "-" : "%.1f", fnum(ele));
					snprintf(hs, sizeof hs, isnan(fnum(hd)) ? "-" : "%.1f", fnum(hd));
					snprintf(ss, sizeof ss, isnan(fnum(sat)) ? "-" : "%.0f", fnum(sat));
					put(t, name, "fix", "%.7f\t%.7f\t%s\t%s\t%s\t1\tgpx", x, y, as, ss, hs);
					last = t;
					n++;
				}
			}
		}
		nx = 0;
		txt[0] = 0;
	}
	if (f != stdin)
		fclose(f);
	if (bad) {
		put(last == NOTIME ? 0 : last, name, "bad", "%ld\tgpx", bad);
		warn("%ld unusable track points", bad);
	}
	fin();
	return n ? EOK : EFAIL;
}

static const char hcmd[] =
	"usage: radscope src cmd [options] -- <command ...>\n"
	"make the output lines of any command into records\n"
	"  -n name    source name, default cmd\n"
	"  -k key     record key, default line\n"
	"  -t fields  fields holding the time, e.g. 1 or 1-3; parsed as UNIX time, ISO 8601\n"
	"             or syslog date; default is arrival time\n"
	"  -T regex   the time is in lines matching regex and applies to those that follow\n"
	"  -l a,b,c   field labels\n"
	"  -L regex   the labels are in the line matching regex\n"
	"  -g regex   keep only matching lines\n"
	"  -v regex   drop matching lines\n"
	"  -e s/re/x/ replace matches, done before splitting\n"
	"  -s chars   field separators, default blanks; each character separates\n"
	"  -c fields  keep these fields in this order, e.g. 2,5-7\n"
	"  -r secs    run the command again at this period\n"
	"  -N count   with -r: stop after this many runs\n"
	"  -o file    save the raw output lines before any transformation\n"
	"regular expressions are POSIX extended\n";

static int
fieldlist(const char *s, int *o, int max)
{
	int n = 0, a, b;
	char *e;

	while (*s) {
		if (*s == 'f')
			s++;
		a = b = strtol(s, &e, 10);
		if (e == s)
			die(EUSE, "bad field list");
		s = e;
		if (*s == '-') {
			s++;
			if (*s == 'f')
				s++;
			b = strtol(s, &e, 10);
			if (e == s)
				b = 99;
			s = e;
		}
		if (a < 1 || b < a)
			die(EUSE, "bad field list");
		for (; a <= b && n < max; a++)
			o[n++] = a;
		if (*s == ',')
			s++;
		else if (*s)
			die(EUSE, "bad field list");
	}
	return n;
}

static int64_t
anytime(const char *s)
{
	static const char *mon = "JanFebMarAprMayJunJulAugSepOctNovDec";
	int64_t t;
	double v = fnum(s);
	char m[4];
	int d, h, mi, se;
	const char *p;

	if (!isnan(v) && v > 1e8 && v < 1e11)
		return llround(v * 1000);
	t = isotime(s);
	if (t != NOTIME)
		return t;
	if (sscanf(s, "%3s %d %d:%d:%d", m, &d, &h, &mi, &se) == 5 && strlen(m) == 3 && (p = strstr(mon, m)) && (p - mon) % 3 == 0) {
		time_t n = time(0);
		struct tm tm;
		gmtime_r(&n, &tm);
		t = (days(tm.tm_year + 1900, (p - mon) / 3 + 1, d) * 86400 + h * 3600 + mi * 60 + se) * 1000;
		if (t > now_ms() + 86400000LL)
			t = (days(tm.tm_year + 1899, (p - mon) / 3 + 1, d) * 86400 + h * 3600 + mi * 60 + se) * 1000;
		return t;
	}
	return NOTIME;
}

static void
rcomp(regex_t *r, const char *s)
{
	char e[128];
	int k = regcomp(r, s, REG_EXTENDED);

	if (k) {
		regerror(k, r, e, sizeof e);
		die(EUSE, "%s: %s", s, e);
	}
}

static int
splitl(char *s, const char *sep, char **f, int max)
{
	int n = 0;

	if (!sep) {
		while (n < max) {
			s += strspn(s, " \t\r");
			if (!*s)
				break;
			f[n++] = s;
			s += strcspn(s, " \t\r");
			if (*s)
				*s++ = 0;
		}
		return n;
	}
	while (n < max) {
		f[n++] = s;
		s += strcspn(s, sep);
		if (!*s)
			break;
		*s++ = 0;
	}
	return n;
}

static int
srccmd(int argc, char **argv)
{
	const char *name = "cmd", *key = "line", *sep = 0, *lab = 0, *save = 0, *sa = 0;
	char rep[256], sre[256];
	int tf[16], cf[FMAX], nt = 0, nc = 0, c, i, st = 0, bn = 0;
	regex_t g, v, L, T, S;
	int hg = 0, hv = 0, hL = 0, hT = 0, hS = 0, runs = 0, maxr = 0, code = EOK;
	double per = 0;
	int64_t next, at, last = NOTIME, lt = NOTIME, t;
	FILE *sf = 0;
	static struct lr l;
	char *s, *f[FMAX], b[LMAX * 2], ts[256], e[LMAX];
	size_t n;
	int p[2];
	pid_t pid;

	while ((c = getopt(argc, argv, "+n:k:t:T:l:L:g:v:e:s:c:r:N:o:h")) != -1)
		switch (c) {
		case 'n': name = optarg; break;
		case 'k': key = optarg; break;
		case 't': nt = fieldlist(optarg, tf, LEN(tf)); break;
		case 'T': rcomp(&T, optarg); hT = 1; break;
		case 'l': lab = optarg; break;
		case 'L': rcomp(&L, optarg); hL = 1; break;
		case 'g': rcomp(&g, optarg); hg = 1; break;
		case 'v': rcomp(&v, optarg); hv = 1; break;
		case 'e': sa = optarg; break;
		case 's': sep = optarg; break;
		case 'c': nc = fieldlist(optarg, cf, LEN(cf)); break;
		case 'r': per = num(optarg); break;
		case 'N': maxr = (int)inum(optarg); break;
		case 'o': save = optarg; break;
		default: usage(hcmd);
		}
	if (optind >= argc || !okname(name) || !okname(key))
		usage(hcmd);
	if (sa) {
		const char *m = 0, *z = 0;
		if (sa[0] != 's' || !sa[1] || !(m = strchr(sa + 2, sa[1])) || !(z = strchr(m + 1, sa[1])) || m - sa > 250 || z - m > 250)
			die(EUSE, "bad substitution: %s", sa);
		memcpy(sre, sa + 2, m - sa - 2);
		sre[m - sa - 2] = 0;
		memcpy(rep, m + 1, z - m - 1);
		rep[z - m - 1] = 0;
		rcomp(&S, sre);
		hS = 1;
	}
	if (save && !(sf = fopen(save, "a")))
		die(EFAIL, "%s: %s", save, strerror(errno));
	argv += optind;
	next = mono_us();
	e[0] = 0;
	for (i = 0; argv[i] && bn < (int)sizeof e - 1; i++)
		bn += snprintf(e + bn, sizeof e - bn, "%s%s", i ? " " : "", argv[i]);
	e[400] = 0;
	session(now_ms(), name, "live", "cmd", e, llround(per * 1e6), entropy());
	if (lab)
		put(now_ms(), name, "label", "%s\t%s", key, lab);
	do {
		if (pipe(p))
			die(EFAIL, "pipe: %s", strerror(errno));
		fflush(stdout);
		if (sf)
			fflush(sf);
		at = now_ms();
		pid = fork();
		if (pid < 0)
			die(EFAIL, "fork: %s", strerror(errno));
		if (pid == 0) {
			dup2(p[1], 1);
			close(p[0]);
			if (p[1] > 2)
				close(p[1]);
			if (argv[1])
				execvp(argv[0], argv);
			else
				execl("/bin/sh", "sh", "-c", argv[0], (char *)0);
			fprintf(stderr, "radscope src: %s: %s\n", argv[0], strerror(errno));
			_exit(127);
		}
		close(p[1]);
		lrinit(&l, p[0], 0);
		while ((i = lrget(&l, &s, &n)) != 0) {
			t = per > 0 ? at : now_ms();
			if (last != NOTIME && t < last)
				t = last;
			if (i < 0) {
				put(t, name, "bad", "1\tlength");
				continue;
			}
			if (sf) {
				fwrite(s, 1, n, sf);
				putc('\n', sf);
			}
			memcpy(b, s, n);
			b[n] = 0;
			for (i = 0; i < (int)n; i++)
				if (!b[i])
					b[i] = ' ';
			if (hT && !regexec(&T, b, 0, 0, 0)) {
				int q = splitl(b, sep, f, FMAX), k;
				ts[0] = 0;
				for (k = 0; k < nt; k++)
					if (tf[k] <= q && strlen(ts) + strlen(f[tf[k] - 1]) + 2 < sizeof ts)
						sprintf(ts + strlen(ts), "%s%s", k ? " " : "", f[tf[k] - 1]);
				lt = anytime(ts);
				continue;
			}
			if (hL && !regexec(&L, b, 0, 0, 0)) {
				int q = splitl(b, sep, f, FMAX), k;
				e[0] = 0;
				for (k = 0; k < (nc ? nc : q); k++) {
					int z = nc ? cf[k] - 1 : k;
					char w[128];
					size_t y, m;
					if (z >= q)
						continue;
					for (y = m = 0; f[z][y] && m < 60; y++)
						if ((f[z][y] >= '0' && f[z][y] <= '9') || (f[z][y] >= 'a' && f[z][y] <= 'z') || (f[z][y] >= 'A' && f[z][y] <= 'Z') || f[z][y] == '_')
							w[m++] = f[z][y];
					w[m] = 0;
					if (strlen(e) + m + 2 < 2000)
						sprintf(e + strlen(e), "%s%s", e[0] ? "," : "", w);
				}
				put(t, name, "label", "%s\t%s", key, e);
				hL = 0;
				regfree(&L);
				continue;
			}
			if ((hg && regexec(&g, b, 0, 0, 0)) || (hv && !regexec(&v, b, 0, 0, 0)))
				continue;
			if (hS) {
				regmatch_t m;
				char o[LMAX * 2];
				size_t on = 0, rl = strlen(rep);
				char *q = b;
				while (*q && !regexec(&S, q, 1, &m, q == b ? 0 : REG_NOTBOL)) {
					if (on + m.rm_so + rl + 2 > LMAX)
						break;
					memcpy(o + on, q, m.rm_so);
					on += m.rm_so;
					memcpy(o + on, rep, rl);
					on += rl;
					if (m.rm_eo == m.rm_so) {
						if (q[m.rm_eo])
							o[on++] = q[m.rm_eo++];
						else
							break;
					}
					q += m.rm_eo;
				}
				scpy(o + on, q, sizeof o - on);
				scpy(b, o, LMAX);
			}
			{
				int q = splitl(b, sep, f, FMAX), k, z, w;
				char tb[32];
				if (nt && !hT) {
					ts[0] = 0;
					for (k = 0; k < nt; k++)
						if (tf[k] <= q && strlen(ts) + strlen(f[tf[k] - 1]) + 2 < sizeof ts)
							sprintf(ts + strlen(ts), "%s%s", k ? " " : "", f[tf[k] - 1]);
					lt = anytime(ts);
					if (lt == NOTIME) {
						put(t, name, "bad", "1\ttime");
						continue;
					}
				}
				if (lt != NOTIME)
					t = lt;
				if (last != NOTIME && t < last) {
					esc(e, 1500, b, strlen(b));
					put(last, name, "late", "%s\\t%s\\t%s\\t%s", tfmt(tb, t), name, key, e);
					continue;
				}
				last = t;
				printf("%s\t%s\t%s", tfmt(tb, t), name, key);
				w = 64;
				for (k = 0; k < (nc ? nc : q) && k < FMAX - 3; k++) {
					z = nc ? cf[k] - 1 : k;
					if (z < q)
						esc(e, sizeof e, f[z], strlen(f[z]));
					else
						strcpy(e, "-");
					w += strlen(e) + 1;
					if (w >= LMAX)
						break;
					printf("\t%s", e);
				}
				putchar('\n');
			}
		}
		close(p[0]);
		while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
			;
		if (!WIFEXITED(st) || WEXITSTATUS(st)) {
			put(last != NOTIME && last > now_ms() ? last : lt != NOTIME && last != NOTIME ? last : now_ms(), name, "diag", "cmd\texit status %d", WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st));
			code = EFAIL;
		} else
			code = EOK;
		runs++;
		if (per > 0 && (!maxr || runs < maxr)) {
			next += llround(per * 1e6);
			fflush(stdout);
			if (next < mono_us())
				next = mono_us();
			while (!quit && mono_us() < next)
				msleep((int)((next - mono_us()) / 1000 + 1));
		}
	} while (per > 0 && !quit && (!maxr || runs < maxr));
	if (sf && fclose(sf))
		code = EFAIL;
	return fin() ? EFAIL : code;
}

struct step { double t, f, d; };
struct zone { double la, lo, cpm, h; };
struct way { double la, lo, d; };

struct fake {
	struct rng r;
	double bg, tau, amp, per, slope;
	int par;
	struct step st[32];
	int nst;
	struct step gap[32];
	int ngap;
	struct step nofix[16];
	int nnf;
	struct zone z[16];
	int nz;
	struct way w[256];
	int nw;
	double spd;
	double next, last, rmax;
	int none;
	double la, lo;
};

static void
fpos(const struct fake *f, double t, double *la, double *lo)
{
	double d = t * f->spd, u;
	int i;

	if (!f->nw)
		return;
	for (i = 1; i < f->nw; i++)
		if (d <= f->w[i].d)
			break;
	if (i >= f->nw) {
		*la = f->w[f->nw - 1].la;
		*lo = f->w[f->nw - 1].lo;
		return;
	}
	u = (d - f->w[i - 1].d) / (f->w[i].d - f->w[i - 1].d);
	*la = f->w[i - 1].la + u * (f->w[i].la - f->w[i - 1].la);
	*lo = f->w[i - 1].lo + u * (f->w[i].lo - f->w[i - 1].lo);
	if (*lo > 180)
		*lo -= 360;
	if (*lo < -180)
		*lo += 360;
}

static double
frate(const struct fake *f, double t)
{
	double r = f->bg, m = 1, la = 0, lo = 0, d;
	int i;

	for (i = 0; i < f->nst; i++)
		if (t >= f->st[i].t && (f->st[i].d <= 0 || t < f->st[i].t + f->st[i].d))
			m *= f->st[i].f;
	if (f->amp)
		m *= 1 + f->amp * sin(6.283185307179586 * t / f->per);
	m *= 1 + f->slope * t / 3600;
	r *= m > 0 ? m : 0;
	if (f->nz && f->nw) {
		fpos(f, t, &la, &lo);
		for (i = 0; i < f->nz; i++) {
			d = gdist(la, lo, f->z[i].la, f->z[i].lo) / f->z[i].h;
			r += f->z[i].cpm / (1 + d * d);
		}
	}
	return r / 60;
}

static double
fevent(struct fake *f)
{
	double t = f->next;

	f->none = 0;
	for (;;) {
		t += rexp(&f->r) / f->rmax;
		if (runi(&f->r) * f->rmax > frate(f, t)) {
			if (t - f->next < 3600)
				continue;
			f->none = 1;
			f->next = t;
			return t;
		}
		if (t - f->last < f->tau) {
			if (f->par)
				f->last = t;
			continue;
		}
		f->last = t;
		f->next = t;
		return t;
	}
}

static const char hfake[] =
	"usage: radscope src fake [options]\n"
	"deterministic simulator; every record stream is a function of the options only\n"
	"  -S seed      default 1\n"
	"  -T secs      duration, default 3600; 0 for ever\n"
	"  -i secs      poll interval, default 1\n"
	"  -t time      start, UNIX seconds, default 1700000000 (now with -r)\n"
	"  -r speed     pace output at this multiple of real time\n"
	"  -b cpm       background, default 30\n"
	"  -k sens      sensitivity in CPM/(uSv/h); default none\n"
	"  -d us[,p]    dead time; with ,p paralyzable\n"
	"  -c count     counter start value\n"
	"  -s t:f[:d]   multiply the rate by f from t for d seconds (repeatable)\n"
	"  -a amp:per   sinusoidal drift, relative amplitude and period in s\n"
	"  -l slope     linear drift, relative change per hour\n"
	"  -g t:d[:r]   link down from t for d seconds; r: the counter restarts (repeatable)\n"
	"  -w path:spd  waypoints lat,lon;lat,lon;... driven at spd m/s; adds fix records\n"
	"  -z la,lo,cpm,h  source region: adds cpm/(1+(dist/h)^2), h in m (repeatable)\n"
	"  -x t:d       no GPS fix from t for d seconds (repeatable)\n"
	"  -e m         GPS error, standard deviation in m, default 0\n"
	"  -j ms        standard deviation of poll time jitter, default 0\n"
	"  -P           pulse mode: one pulse record per pulse, no counter\n"
	"  -q           only dpc or pulse records\n"
	"  -n name      source name, default fake\n";

static int
nums(const char *s, char sep, double *v, int max)
{
	int n = 0;
	char *e;

	while (n < max) {
		v[n++] = strtod(s, &e);
		if (e == s)
			die(EUSE, "bad number in %s", s);
		s = e;
		if (!*s)
			return n;
		if (*s++ != sep)
			die(EUSE, "bad list near %s", s - 1);
	}
	die(EUSE, "too many values");
	return 0;
}

static int
infake(const struct step *g, int n, double t)
{
	int i;

	for (i = 0; i < n; i++)
		if (t > g[i].t && t <= g[i].t + g[i].d)
			return i + 1;
	return 0;
}

static int
srcfake(int argc, char **argv)
{
	static struct fake f;
	struct gc g;
	const char *name = "fake";
	double T = 3600, dt = 1, spd = 0, v[4], ev, t, sens = 0, gerr = 0, jit = 0, rm, pt = 0;
	int64_t t0 = 1700000000000LL, m0, k, us, ms, seq = 0, pseq = 0, lp = 0;
	uint64_t seed = 1;
	uint32_t cnt = 0;
	int c, pul = 0, q = 0, i, ht = 0, gi;
	char *s, b[64], gs[2][32];
	struct rng gr;

	f.bg = 30;
	f.per = 1;
	f.last = -1e9;
	while ((c = getopt(argc, argv, "S:T:i:t:r:b:k:d:c:s:a:l:g:w:z:x:e:j:Pqn:h")) != -1)
		switch (c) {
		case 'S': seed = (uint64_t)inum(optarg); break;
		case 'T': T = num(optarg); break;
		case 'i': dt = num(optarg); break;
		case 't': t0 = llround(num(optarg) * 1000); ht = 1; break;
		case 'r': spd = num(optarg); break;
		case 'b': f.bg = num(optarg); break;
		case 'k': sens = num(optarg); break;
		case 'd':
			f.tau = strtod(optarg, &s) / 1e6;
			f.par = !strcmp(s, ",p");
			if (*s && !f.par)
				usage(hfake);
			break;
		case 'c': cnt = (uint32_t)inum(optarg); break;
		case 's':
			v[2] = 0;
			if (f.nst == LEN(f.st) || nums(optarg, ':', v, 3) < 2)
				usage(hfake);
			f.st[f.nst].t = v[0];
			f.st[f.nst].f = v[1];
			f.st[f.nst++].d = v[2];
			break;
		case 'a':
			if (nums(optarg, ':', v, 2) != 2 || v[1] <= 0)
				usage(hfake);
			f.amp = v[0];
			f.per = v[1];
			break;
		case 'l': f.slope = num(optarg); break;
		case 'g':
			scpy(b, optarg, sizeof b);
			s = strstr(b, ":r");
			if (s)
				*s = 0;
			if (f.ngap == LEN(f.gap) || nums(b, ':', v, 2) != 2)
				usage(hfake);
			f.gap[f.ngap].t = v[0];
			f.gap[f.ngap].d = v[1];
			f.gap[f.ngap++].f = s != 0;
			break;
		case 'x':
			if (f.nnf == LEN(f.nofix) || nums(optarg, ':', v, 2) != 2)
				usage(hfake);
			f.nofix[f.nnf].t = v[0];
			f.nofix[f.nnf++].d = v[1];
			break;
		case 'z':
			if (f.nz == LEN(f.z) || nums(optarg, ',', v, 4) != 4 || v[3] <= 0)
				usage(hfake);
			f.z[f.nz].la = v[0];
			f.z[f.nz].lo = v[1];
			f.z[f.nz].cpm = v[2];
			f.z[f.nz++].h = v[3];
			break;
		case 'w':
			s = strchr(optarg, ':');
			if (!s)
				usage(hfake);
			f.spd = num(s + 1);
			*s = 0;
			for (s = strtok(optarg, ";"); s && f.nw < LEN(f.w); s = strtok(0, ";")) {
				if (nums(s, ',', v, 2) != 2)
					usage(hfake);
				f.w[f.nw].la = v[0];
				f.w[f.nw].lo = v[1];
				if (f.nw) {
					double d = v[1] - f.w[f.nw - 1].lo;
					if (d > 180)
						f.w[f.nw].lo -= 360;
					if (d < -180)
						f.w[f.nw].lo += 360;
					f.w[f.nw].d = f.w[f.nw - 1].d + gdist(f.w[f.nw - 1].la, f.w[f.nw - 1].lo, v[0], f.w[f.nw].lo);
				}
				f.nw++;
			}
			break;
		case 'e': gerr = num(optarg); break;
		case 'j': jit = num(optarg); break;
		case 'P': pul = 1; break;
		case 'q': q = 1; break;
		case 'n': name = optarg; break;
		default: usage(hfake);
		}
	if (optind < argc || dt < 0.001 || f.bg < 0 || f.tau < 0 || !okname(name))
		usage(hfake);
	if (spd > 0 && !ht)
		t0 = now_ms();
	rseed(&f.r, seed);
	rseed(&gr, seed ^ 0x5bd1e995);
	rm = f.bg;
	for (i = 0, t = 1; i < f.nst; i++)
		if (f.st[i].f > 1)
			t *= f.st[i].f;
	rm *= t * (1 + fabs(f.amp)) * (1 + (f.slope > 0 ? f.slope * (T > 0 ? T : 8.64e6) / 3600 : 0));
	for (i = 0; i < f.nz; i++)
		rm += f.z[i].cpm;
	f.rmax = rm / 60;
	gcinit(&g, name);
	g.period = llround(dt * 1e6);
	if (!q) {
		session(t0, name, "sim", pul ? "fake-pulse" : "fake", "-", g.period, seed);
		put(t0, name, "id", "Rad Pro simulator\tradscope %s\t%llu", VERSION, (unsigned long long)seed);
		if (sens > 0)
			put(t0, name, "cfg", "tubeSensitivity\t%.3f\tcpm/(uSv/h)", sens);
		if (f.tau > 0)
			put(t0, name, "cfg", "tubeDeadTime\t%.7f\ts(bound)", f.tau);
		put(t0, name, "cfg", "tubeDeadTimeCompensation\t0.0000000\ts");
	}
	m0 = mono_us();
	ev = f.rmax > 0 ? fevent(&f) : 1e300;
	if (pul) {
		while (!quit && (T <= 0 || ev < T)) {
			us = llround(ev * 1e6);
			if (spd > 0) {
				int64_t w = m0 + (int64_t)(us / spd);
				while (!quit && mono_us() < w) {
					fflush(stdout);
					msleep((int)((w - mono_us()) / 1000 + 1));
				}
			}
			if (!f.none)
				put(t0 + us / 1000, name, "pulse", "%lld\t%lu\t%lld\t%lld\t0", (long long)pseq++, (unsigned long)(uint32_t)us, (long long)us, (long long)us);
			ev = fevent(&f);
		}
		return fin();
	}
	if (!q)
		gccount(&g, t0, seq++, cnt, 0, 0);
	for (k = 1; !quit && (T <= 0 || k * dt <= T + 1e-9); k++) {
		t = k * dt;
		if (jit > 0) {
			double jj = rnorm(&f.r) * jit / 1000;
			jj = jj > dt / 3 ? dt / 3 : jj < -dt / 3 ? -dt / 3 : jj;
			t += jj;
		}
		us = llround(t * 1e6);
		ms = t0 + us / 1000;
		for (; ev <= t; ev = fevent(&f)) {
			cnt += !f.none;
			lp += !f.none;
		}
		if (spd > 0) {
			int64_t w = m0 + (int64_t)(us / spd);
			while (!quit && mono_us() < w) {
				fflush(stdout);
				msleep((int)((w - mono_us()) / 1000 + 1));
			}
		}
		if (f.nw && k * dt - pt >= 0.999999) {
			double la = 0, lo = 0;
			pt = k * dt;
			fpos(&f, t, &la, &lo);
			if (gerr > 0) {
				la += rnorm(&gr) * gerr / 111195;
				lo += rnorm(&gr) * gerr / 111195 / cos(la * 0.017453292519943295);
			}
			if (infake(f.nofix, f.nnf, t))
				put(ms, name, "fix", "-\t-\t-\t-\t-\t0\thost");
			else
				put(ms, name, "fix", "%.7f\t%.7f\t%.1f\t9\t%.1f\t1\thost", la, lo, 100 + 50 * sin(t / 600), gerr > 0 ? gerr / 5 + 0.5 : 1.0);
		}
		gi = infake(f.gap, f.ngap, t);
		if (gi) {
			g.gone = 1;
			if (f.gap[gi - 1].f)
				cnt = 0;
			continue;
		}
		if (q) {
			if (g.gone) {
				put(ms, name, "gap", "%s\t%s\tdisconnect", tfmt(gs[0], g.t ? g.t : t0), tfmt(gs[1], ms));
				g.gone = 0;
			}
			put(ms, name, "dpc", "%lld\t%lld\tok\t%lld\t%lld", (long long)lp, (long long)(us - g.mono), (long long)seq, (long long)seq + 1);
			lp = 0;
			seq++;
			g.mono = us;
			g.t = ms;
		} else {
			gccount(&g, ms, seq++, cnt, us, 0);
			if (seq % 60 == 0)
				put(ms, name, "bat", "%.3f", 4.1 - 0.4 * (T > 0 ? t / T : 0));
		}
		if (spd > 0)
			fflush(stdout);
	}
	return fin();
}

static const char hsrc[] =
	"usage: radscope src gc03|gps|gpx|cmd|fake ...\n"
	"write records of a source to standard output; `radscope src <kind> -h` for each\n"
	"  gc03   Rad Pro device on a serial port (-p pulse times, -d data log)\n"
	"  gps    NMEA receiver\n"
	"  gpx    recorded track\n"
	"  cmd    output of any command\n"
	"  fake   simulator\n";

int
csrc(int argc, char **argv)
{
	static const struct {
		const char *n;
		int (*f)(int, char **);
		const char *h;
	} t[] = {
		{"gc03", srcgc03, hgc03}, {"gps", srcgps, hgps}, {"gpx", srcgpx, hgpx},
		{"cmd", srccmd, hcmd}, {"fake", srcfake, hfake}
	};
	int i;

	if (cmdhelp(argc, argv, hsrc))
		return EOK;
	if (argc < 2)
		usage(hsrc);
	for (i = 0; i < LEN(t); i++)
		if (!strcmp(argv[1], t[i].n)) {
			if (cmdhelp(argc - 1, argv + 1, t[i].h))
				return EOK;
			sigs();
			return t[i].f(argc - 1, argv + 1);
		}
	usage(hsrc);
	return EUSE;
}
