/*
 * Copyright (C) 2026 Ivan Gaydardzhiev
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "term.h"
#include <ctype.h>
#include <dirent.h>
#include <getopt.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>

#define NSRC 64
#define NGRP 16
#define NPANE 64
#define NWS 16
#define NPID 512
#define NARG 64
#define CHUNK 65536
#define FOREVER INT64_MAX
#define CBAR RGB(60, 60, 60)
#define CFOC RGB(40, 70, 120)
#define CERR RGB(240, 110, 110)
#define CHI RGB(240, 200, 60)

struct ix {
	int64_t off, t;
};

struct spool {
	int fd, own, ended;
	int64_t size, scan, first, last;
	struct ix *ix;
	int ni, ci;
	char part[LMAX];
	size_t np;
	int skip, sim, live, full;
	int64_t arr;
};

struct proc {
	pid_t pid;
	int in, out, err, status, dead;
	char msg[200];
	size_t nm;
};

struct group;

struct cons {
	struct spool *sp;
	struct group *g;
	int gated;
	int64_t off, last;
	char *q;
	size_t h, n, cap;
	int mid;
};

struct src {
	char name[32];
	char *spec;
	int up;
	char cmd[LMAX];
	int same;
	struct spool sp;
	struct proc p;
};

struct inst {
	int used, src, stopped;
	struct group *g;
	struct spool sp;
	struct proc p;
	struct cons c;
};

struct group {
	char name[32];
	int64_t t, cur, sel0, sel1, anchor;
	int live, paused;
	double speed, frac;
	int link;
	int64_t delta;
};

struct pane {
	int used, id, ws, grp, src;
	char *arg[NARG];
	int na;
	struct proc p;
	struct cons c;
	int cols, rows, sent, dirty, wait, seq, fails, hold;
	int64_t asked, born, retry;
	struct cell *cell, *pend;
	int cc, cr, pc, pr, inf;
	char ln[16384];
	size_t nl;
	int lskip;
	int64_t nowsent;
	char why[256];
	long frames;
};

struct node {
	int kind;
	double w;
	struct node *up, *kid, *next;
	int pane, x, y, cols, rows;
};

struct wspace {
	char name[32];
	struct node *root, *foc, *max;
};

struct bind {
	char *key, *cmd;
};

static struct src src[NSRC];
static int nsrc;
static struct inst ins[NSRC];
static struct group grp[NGRP];
static int ngrp;
static struct pane pn[NPANE];
static struct wspace ws[NWS];
static int nws, cw;
static struct bind *bd;
static int nbd;
static struct { char *k, *v; } vars[64];
static int nvars;
static char *hist[512];
static int nhist;
static const char *histf;
static int prof;
static long nfr;
static pid_t *pids;
static struct term tm;
static int W = 80, H = 24, headless, redraw = 1, stopui, plain, fps = 10, gmode = -1, gdepth = -1, smode = -1, sdepth = -1, moved;
static double gasp = 2;
static char msg[512], notes[1024];
static int msgerr;
static char cl[1024], keyseq[64];
static int cn, cp, prompt, hpos, searching;
static char sq[128];
static char *help;
static int helpoff;
static struct cell *scr;
static char self[1024];

static int run(const char *line);

static void __attribute__((format(printf, 2, 3)))
say(int e, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(msg, sizeof msg, fmt, ap);
	va_end(ap);
	msgerr = e;
	redraw = 1;
	if (e && headless)
		warn("%s", msg);
}

static void
pidadd(pid_t p)
{
	int i;

	for (i = 0; i < NPID; i++)
		if (!pids[i]) {
			pids[i] = p;
			return;
		}
}

static void
piddel(pid_t p)
{
	int i;

	for (i = 0; i < NPID; i++)
		if (pids[i] == p)
			pids[i] = 0;
}

static int
spawn(struct proc *p, int in, int out, const char *sh, char **av)
{
	int a[2] = {-1, -1}, b[2] = {-1, -1}, e[2] = {-1, -1}, i;
	sigset_t ss;

	memset(p, 0, sizeof *p);
	p->in = p->out = p->err = -1;
	if ((in && pipe2(a, O_CLOEXEC)) || (out && pipe2(b, O_CLOEXEC)) || pipe2(e, O_CLOEXEC) || (p->pid = fork()) < 0) {
		for (i = 0; i < 2; i++) {
			if (a[i] >= 0)
				close(a[i]);
			if (b[i] >= 0)
				close(b[i]);
			if (e[i] >= 0)
				close(e[i]);
		}
		p->pid = 0;
		p->dead = 1;
		snprintf(p->msg, sizeof p->msg, "%s", strerror(errno));
		return -1;
	}
	if (!p->pid) {
		setpgid(0, 0);
		sigemptyset(&ss);
		sigprocmask(SIG_SETMASK, &ss, 0);
		for (i = 1; i < 32; i++)
			signal(i, SIG_DFL);
		i = in ? a[0] : open("/dev/null", O_RDONLY);
		dup2(i, 0);
		dup2(out ? b[1] : open("/dev/null", O_WRONLY), 1);
		dup2(e[1], 2);
		if (sh)
			execl("/bin/sh", "sh", "-c", sh, (char *)0);
		else
			execv("/proc/self/exe", av);
		_exit(127);
	}
	setpgid(p->pid, p->pid);
	pidadd(p->pid);
	if (in) {
		close(a[0]);
		p->in = a[1];
		nonblock(p->in);
	}
	if (out) {
		close(b[1]);
		p->out = b[0];
		nonblock(p->out);
	}
	close(e[1]);
	p->err = e[0];
	nonblock(p->err);
	return 0;
}

static void
shut(int *fd)
{
	if (*fd >= 0)
		close(*fd);
	*fd = -1;
}

static void
pkill_(struct proc *p)
{
	shut(&p->in);
	shut(&p->out);
	shut(&p->err);
	if (p->pid > 0 && !p->dead) {
		kill(-p->pid, SIGKILL);
		while (waitpid(p->pid, &p->status, 0) < 0 && errno == EINTR)
			;
		piddel(p->pid);
	}
	memset(p, 0, sizeof *p);
	p->in = p->out = p->err = -1;
}

static void
pterm(struct proc *p)
{
	int i;

	if (p->pid > 0 && !p->dead) {
		kill(-p->pid, SIGTERM);
		for (i = 0; i < 50 && !p->dead; i++) {
			if (waitpid(p->pid, &p->status, WNOHANG) == p->pid) {
				kill(-p->pid, SIGKILL);
				piddel(p->pid);
				p->dead = 1;
			} else
				msleep(10);
		}
	}
	pkill_(p);
}

static void
rderr(struct proc *p)
{
	char b[1024];
	ssize_t n;
	int i;

	if (p->err < 0)
		return;
	while ((n = read(p->err, b, sizeof b)) > 0)
		for (i = 0; i < n; i++) {
			if (b[i] == '\n')
				p->nm = 0;
			else if (p->nm < sizeof p->msg - 1) {
				p->msg[p->nm++] = (unsigned char)b[i] < 32 ? ' ' : b[i];
				p->msg[p->nm] = 0;
			}
		}
	if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR))
		shut(&p->err);
}

static int
reap(struct proc *p)
{
	if (p->pid <= 0 || p->dead || waitpid(p->pid, &p->status, WNOHANG) != p->pid)
		return 0;
	rderr(p);
	piddel(p->pid);
	p->dead = 1;
	return 1;
}

static int
failed(const struct proc *p)
{
	return p->dead && (!WIFEXITED(p->status) || WEXITSTATUS(p->status));
}

static void
pwhy(const struct proc *p, char *b, size_t n)
{
	if (WIFSIGNALED(p->status))
		snprintf(b, n, "killed by signal %d%s%s", WTERMSIG(p->status), p->msg[0] ? ": " : "", p->msg);
	else
		snprintf(b, n, "exit %d%s%s", WEXITSTATUS(p->status), p->msg[0] ? ": " : "", p->msg);
}

static int
tmpspool(void)
{
	const char *d = getenv("TMPDIR");
	char b[1024];
	int fd;

	snprintf(b, sizeof b, "%s/radscope.XXXXXX", d && *d ? d : "/tmp");
	fd = mkostemp(b, O_CLOEXEC);
	if (fd >= 0)
		unlink(b);
	return fd;
}

static void
spinit(struct spool *s, int fd, int own)
{
	free(s->ix);
	if (s->own && s->fd >= 0)
		close(s->fd);
	memset(s, 0, sizeof *s);
	s->fd = fd;
	s->own = own;
	s->first = s->last = NOTIME;
}

static int64_t
ltime(const char *s, size_t n)
{
	const char *e = memchr(s, '\t', n);
	char b[32];

	if (!e || e - s >= (int)sizeof b || *s == '!')
		return NOTIME;
	memcpy(b, s, e - s);
	b[e - s] = 0;
	return tparse(b);
}

static void
spline(struct spool *s, const char *l, size_t n, int64_t off)
{
	int64_t t = ltime(l, n);
	const char *k, *e = l + n;

	if (t == NOTIME)
		return;
	s->arr = mono_us();
	if (s->first == NOTIME || t < s->first)
		s->first = t;
	if (!s->ni || off - s->ix[s->ni - 1].off >= CHUNK) {
		if (s->ni == s->ci) {
			s->ci = s->ci * 2 + 64;
			s->ix = realloc(s->ix, s->ci * sizeof *s->ix);
			if (!s->ix)
				die(EFAIL, "out of memory");
		}
		s->ix[s->ni].off = off;
		s->ix[s->ni++].t = s->last == NOTIME ? t : s->last;
	}
	if (s->last == NOTIME || t > s->last)
		s->last = t;
	k = memchr(l, '\t', n);
	k = k ? memchr(k + 1, '\t', e - k - 1) : 0;
	if (k && e - k > 9 && !memcmp(k + 1, "session\t", 8)) {
		k = memchr(k + 9, '\t', e - k - 9);
		if (k && e - k > 4) {
			s->sim |= !memcmp(k + 1, "sim", 3);
			s->live |= !memcmp(k + 1, "live", 4);
		}
	}
}

static void
spadd(struct spool *s, const char *b, size_t n)
{
	const char *e;
	size_t k;

	while (n) {
		e = memchr(b, '\n', n);
		k = e ? (size_t)(e - b) + 1 : n;
		if (s->np + k > sizeof s->part)
			s->skip = 1;
		if (!s->skip)
			memcpy(s->part + s->np, b, k);
		s->np += s->skip ? 0 : k;
		if (e) {
			if (!s->skip && s->part[0] != '!') {
				errno = ENOSPC;
				if (pwrite(s->fd, s->part, s->np, s->size) != (ssize_t)s->np) {
					s->full = errno;
					s->np = 0;
					return;
				}
				spline(s, s->part, s->np - 1, s->size);
				s->size += s->np;
				s->scan = s->size;
			}
			s->np = 0;
			s->skip = 0;
		}
		b += k;
		n -= k;
	}
	moved = 1;
}

static int
spscan(struct spool *s)
{
	static char b[1 << 20];
	struct stat st;
	ssize_t n;
	char *p, *e;

	if (s->own || s->fd < 0)
		return 0;
	if (s->scan >= s->size) {
		if (!fstat(s->fd, &st))
			s->size = st.st_size;
		if (s->scan >= s->size)
			return 0;
	}
	n = pread(s->fd, b, sizeof b, s->scan);
	if (n <= 0)
		return 0;
	for (p = b; (e = memchr(p, '\n', b + n - p)); p = e + 1)
		spline(s, p, e - p, s->scan + (p - b));
	if (p == b) {
		s->scan = s->size;
		return 0;
	}
	s->scan += p - b;
	moved = 1;
	return 1;
}

static int64_t
gtime(struct group *g)
{
	int64_t t;

	if (g->link < 0)
		return g->live ? FOREVER : g->t;
	t = gtime(&grp[g->link]);
	if (t == FOREVER)
		return t;
	return t + g->delta;
}

static void
cfree(struct cons *c)
{
	free(c->q);
	memset(c, 0, sizeof *c);
}

static void
cput(struct cons *c, const char *b, size_t n)
{
	if (c->h && c->h == c->n)
		c->h = c->n = 0;
	if (c->n + n > c->cap) {
		if (c->n > c->h)
			memmove(c->q, c->q + c->h, c->n - c->h);
		c->n -= c->h;
		c->h = 0;
		if (c->n + n > c->cap) {
			c->cap = (c->n + n) * 2;
			c->q = realloc(c->q, c->cap);
			if (!c->q)
				die(EFAIL, "out of memory");
		}
	}
	memcpy(c->q + c->n, b, n);
	c->n += n;
}

static void __attribute__((format(printf, 2, 3)))
ctl(struct cons *c, const char *fmt, ...)
{
	char b[1200];
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = vsnprintf(b, sizeof b - 1, fmt, ap);
	va_end(ap);
	if (n >= (int)sizeof b - 1)
		return;
	b[n++] = '\n';
	cput(c, b, n);
}

static void
cfill(struct cons *c)
{
	static char b[CHUNK];
	int64_t t, lim;
	ssize_t n;
	char *p, *e;

	if (!c->sp || c->sp->fd < 0 || c->n - c->h > CHUNK / 2 || c->off >= c->sp->scan)
		return;
	lim = c->gated ? gtime(c->g) : FOREVER;
	n = c->sp->scan - c->off < (int64_t)sizeof b ? c->sp->scan - c->off : (int64_t)sizeof b;
	n = pread(c->sp->fd, b, n, c->off);
	if (n <= 0)
		return;
	for (p = b; (e = memchr(p, '\n', b + n - p)); p = e + 1) {
		t = ltime(p, e - p);
		if (t != NOTIME && t > lim)
			break;
		if (t != NOTIME) {
			cput(c, p, e - p + 1);
			c->last = t;
			moved = 1;
		}
	}
	if (p == b && n == (ssize_t)sizeof b && !e)
		p = b + n;
	c->off += p - b;
}

static int
cdone(const struct cons *c)
{
	return c->h == c->n && c->sp && c->off >= c->sp->scan;
}

static int
cflush(struct cons *c, int fd)
{
	ssize_t n;

	while (c->h < c->n) {
		n = write(fd, c->q + c->h, c->n - c->h);
		if (n < 0 && errno == EINTR)
			continue;
		if (n < 0)
			return errno == EAGAIN ? 0 : -1;
		c->h += n;
		c->mid = c->q[c->h - 1] != '\n';
		moved = 1;
	}
	return 0;
}

static void
crewind(struct cons *c)
{
	char *e = 0;

	if (c->mid && c->h < c->n)
		e = memchr(c->q + c->h, '\n', c->n - c->h);
	c->n = e ? (size_t)(e - c->q) + 1 : c->h;
	c->off = 0;
	c->last = NOTIME;
}

static struct src *
real(int s)
{
	return src[s].same >= 0 ? &src[src[s].same] : &src[s];
}

static struct src *
root(int s)
{
	while (src[s].up >= 0)
		s = src[s].up;
	return real(s);
}

static struct spool *spoolof(int s, struct group *g);

static void
istart(struct inst *i)
{
	spinit(&i->sp, tmpspool(), 1);
	cfree(&i->c);
	i->c.g = i->g;
	i->c.gated = src[src[i->src].up].up < 0;
	i->c.last = NOTIME;
	i->stopped = 0;
	if (i->sp.fd < 0) {
		i->p.dead = 1;
		scpy(i->p.msg, strerror(errno), sizeof i->p.msg);
		return;
	}
	spawn(&i->p, 1, 1, src[i->src].cmd, 0);
}

static struct inst *
instof(int s, struct group *g)
{
	int k;

	for (k = 0; k < NSRC; k++)
		if (ins[k].used && ins[k].src == s && ins[k].g == g)
			return &ins[k];
	return 0;
}

static struct spool *
spoolof(int s, struct group *g)
{
	struct inst *i;
	int k;

	if (s < 0)
		return 0;
	if (src[s].up < 0)
		return &real(s)->sp;
	i = instof(s, g);
	if (i)
		return &i->sp;
	for (k = 0; k < NSRC && ins[k].used; k++)
		;
	if (k == NSRC) {
		say(1, "too many derived streams");
		return 0;
	}
	i = &ins[k];
	memset(i, 0, sizeof *i);
	i->used = 1;
	i->src = s;
	i->g = g;
	i->sp.fd = -1;
	istart(i);
	i->c.sp = spoolof(src[s].up, g);
	return &i->sp;
}

static int
uses(int s, int anc)
{
	for (; s >= 0; s = src[s].up)
		if (s == anc)
			return 1;
	return 0;
}

static void
isweep(void)
{
	int k, j, u;

	for (k = 0; k < NSRC; k++) {
		if (!ins[k].used)
			continue;
		for (u = j = 0; j < NPANE; j++)
			u |= pn[j].used && pn[j].src >= 0 && &grp[pn[j].grp] == ins[k].g && uses(pn[j].src, ins[k].src);
		if (u)
			continue;
		pkill_(&ins[k].p);
		cfree(&ins[k].c);
		spinit(&ins[k].sp, -1, 0);
		ins[k].used = 0;
	}
}

static void
vinit_(struct pane *p)
{
	struct group *g = &grp[p->grp];
	char a[32], b[32];

	p->sent = 0;
	p->wait = 0;
	p->dirty = 1;
	ctl(&p->c, "!cursor\t%s", g->cur == NOTIME ? "-" : tfmt(a, g->cur));
	if (g->sel0 == NOTIME)
		ctl(&p->c, "!sel\t-");
	else
		ctl(&p->c, "!sel\t%s\t%s", tfmt(a, g->sel0), tfmt(b, g->sel1));
}

static void
vstart(struct pane *p)
{
	char *av[NARG + 16], asp[32];
	int n = 0, i;

	pkill_(&p->p);
	cfree(&p->c);
	p->inf = 0;
	p->nl = 0;
	p->lskip = 0;
	p->c.g = &grp[p->grp];
	p->c.last = NOTIME;
	if (p->src >= 0) {
		p->c.gated = src[p->src].up < 0;
		p->c.sp = spoolof(p->src, p->c.g);
	}
	if (!p->na)
		return;
	av[n++] = "radscope";
	av[n++] = "view";
	av[n++] = p->arg[0];
	av[n++] = "--ipc";
	av[n++] = "-m";
	av[n++] = (char *)mnames[gmode < 0 ? tmode() : gmode];
	if ((gdepth < 0 ? tdepth() : gdepth) == DMONO) {
		av[n++] = "-C";
		av[n++] = "mono";
	}
	snprintf(asp, sizeof asp, "%g", gasp);
	av[n++] = "-A";
	av[n++] = asp;
	for (i = 1; i < p->na; i++)
		av[n++] = p->arg[i];
	av[n] = 0;
	spawn(&p->p, 1, 1, 0, av);
	p->born = mono_us();
	p->why[0] = 0;
	p->hold = 0;
	vinit_(p);
}

static void
vdirty(int g)
{
	int i;

	for (i = 0; i < NPANE; i++)
		if (pn[i].used && (g < 0 || pn[i].grp == g))
			pn[i].dirty = 1;
	redraw = 1;
}

static int
master(int g)
{
	while (grp[g].link >= 0)
		g = grp[g].link;
	return g;
}

static void
rewind_(int m)
{
	int i, k;

	for (k = 0; k < NSRC; k++)
		if (ins[k].used && master(ins[k].g - grp) == m) {
			struct spool *up = ins[k].c.sp;
			pkill_(&ins[k].p);
			istart(&ins[k]);
			ins[k].c.sp = up;
		}
	for (i = 0; i < NPANE; i++)
		if (pn[i].used && pn[i].na && master(pn[i].grp) == m) {
			crewind(&pn[i].c);
			ctl(&pn[i].c, "!reset");
			vinit_(&pn[i]);
		}
}

static void
span(int m, int64_t *a, int64_t *b)
{
	int i;

	*a = *b = NOTIME;
	for (i = 0; i < NPANE; i++)
		if (pn[i].used && pn[i].src >= 0 && master(pn[i].grp) == m) {
			struct spool *s = &root(pn[i].src)->sp;
			int64_t d = 0;
			int g;
			for (g = pn[i].grp; grp[g].link >= 0; g = grp[g].link)
				d += grp[g].delta;
			if (s->first == NOTIME)
				continue;
			if (*a == NOTIME || s->first - d < *a)
				*a = s->first - d;
			if (*b == NOTIME || s->last - d > *b)
				*b = s->last - d;
		}
}

static void
settime(int m, int64_t t)
{
	struct group *g = &grp[m];
	int64_t old = g->live ? FOREVER : g->t;

	g->live = t == FOREVER;
	g->t = t;
	g->frac = 0;
	if (t < old)
		rewind_(m);
	vdirty(-1);
}

static int64_t
curtime(int m)
{
	int64_t a, b;

	if (!grp[m].live)
		return grp[m].t;
	span(m, &a, &b);
	return b;
}

static int64_t
neighbour(int m, int64_t t, int dir)
{
	static char b[CHUNK * 2 + LMAX];
	int64_t best = NOTIME, x, off, d;
	int i, j, g;
	ssize_t n;
	char *p, *e;

	for (i = 0; i < NPANE; i++) {
		struct spool *s;
		if (!pn[i].used || pn[i].src < 0 || master(pn[i].grp) != m)
			continue;
		s = &root(pn[i].src)->sp;
		for (d = 0, g = pn[i].grp; grp[g].link >= 0; g = grp[g].link)
			d += grp[g].delta;
		for (j = 0; j < s->ni && s->ix[j].t < t + d; j++)
			;
		j = j > 1 ? j - 2 : 0;
		if (!s->ni)
			continue;
		for (off = s->ix[j].off; off < s->scan; ) {
			int hit = 0;
			n = pread(s->fd, b, sizeof b, off);
			if (n <= 0)
				break;
			for (p = b; (e = memchr(p, '\n', b + n - p)); p = e + 1) {
				x = ltime(p, e - p);
				if (x == NOTIME)
					continue;
				x -= d;
				if (dir > 0 && x > t) {
					if (best == NOTIME || x < best)
						best = x;
					hit = 1;
					break;
				}
				if (dir < 0 && x >= t) {
					hit = 1;
					break;
				}
				if (dir < 0 && (best == NOTIME || x > best))
					best = x;
			}
			if (hit || p == b)
				break;
			off += p - b;
		}
	}
	return best;
}

static void
link_(int m)
{
	int i, g;
	char a[32], b[32];

	for (g = 0; g < ngrp; g++)
		if (grp[g].link >= 0 && master(g) == m) {
			struct group *u = &grp[grp[g].link];
			grp[g].cur = u->cur == NOTIME ? NOTIME : u->cur + grp[g].delta;
			grp[g].sel0 = u->sel0 == NOTIME ? NOTIME : u->sel0 + grp[g].delta;
			grp[g].sel1 = u->sel0 == NOTIME ? NOTIME : u->sel1 + grp[g].delta;
		}
	for (i = 0; i < NPANE; i++)
		if (pn[i].used && pn[i].na && master(pn[i].grp) == m) {
			struct group *q = &grp[pn[i].grp];
			ctl(&pn[i].c, "!cursor\t%s", q->cur == NOTIME ? "-" : tfmt(a, q->cur));
			if (q->sel0 == NOTIME)
				ctl(&pn[i].c, "!sel\t-");
			else
				ctl(&pn[i].c, "!sel\t%s\t%s", tfmt(a, q->sel0), tfmt(b, q->sel1));
			pn[i].dirty = 1;
		}
	redraw = 1;
}

static void
setcur(int g, int64_t t)
{
	int64_t d = 0;
	int m = g;

	for (; grp[m].link >= 0; m = grp[m].link)
		d += grp[m].delta;
	grp[m].cur = t == NOTIME ? t : t - d;
	link_(m);
}

static struct node *
mknode(int kind)
{
	struct node *n = xalloc(sizeof *n);

	n->kind = kind;
	n->w = 1;
	n->pane = -1;
	return n;
}

static int
mkpane(int w)
{
	int i, id, k;

	for (i = 0; i < NPANE && pn[i].used; i++)
		;
	if (i == NPANE) {
		say(1, "at most %d panes", NPANE);
		return -1;
	}
	memset(&pn[i], 0, sizeof pn[i]);
	for (id = 1, k = 0; k < NPANE; k++)
		if (pn[k].used && pn[k].ws == w && pn[k].id == id) {
			id++;
			k = -1;
		}
	pn[i].used = 1;
	pn[i].id = id;
	pn[i].ws = w;
	pn[i].src = -1;
	pn[i].p.in = pn[i].p.out = pn[i].p.err = -1;
	return i;
}

static void
rmpane(int i)
{
	struct pane *p = &pn[i];
	int k;

	pkill_(&p->p);
	cfree(&p->c);
	for (k = 0; k < p->na; k++)
		free(p->arg[k]);
	free(p->cell);
	free(p->pend);
	p->used = 0;
	isweep();
}

static void
rmtree(struct node *n)
{
	struct node *k, *x;

	if (!n)
		return;
	for (k = n->kid; k; k = x) {
		x = k->next;
		rmtree(k);
	}
	if (!n->kind && n->pane >= 0)
		rmpane(n->pane);
	free(n);
}

static struct node *
leaf(struct node *n)
{
	while (n && n->kind)
		n = n->kid;
	return n;
}

static struct node *
nextleaf(struct node *n)
{
	while (n->up && !n->next)
		n = n->up;
	return leaf(n->up ? n->next : n);
}

static struct node *
prevleaf(struct node *n)
{
	struct node *a = n, *b;

	while ((b = nextleaf(a)) != n)
		a = b;
	return a;
}

static void
place(struct node *n, int x, int y, int c, int r)
{
	struct node *k;
	double s = 0, a = 0;
	int cnt = 0, tot, p0, p1;

	n->x = x;
	n->y = y;
	n->cols = c < 0 ? 0 : c;
	n->rows = r < 0 ? 0 : r;
	if (!n->kind)
		return;
	for (k = n->kid; k; k = k->next) {
		s += k->w;
		cnt++;
	}
	tot = n->kind == 1 ? c - (cnt - 1) : r;
	tot = tot < 0 ? 0 : tot;
	for (k = n->kid, cnt = 0; k; k = k->next, cnt++) {
		p0 = (int)(tot * a / s + 0.5);
		a += k->w;
		p1 = (int)(tot * a / s + 0.5);
		if (n->kind == 1)
			place(k, x + p0 + cnt, y, p1 - p0, r);
		else
			place(k, x, y + p0, c, p1 - p0);
	}
}

static void
layout(void)
{
	int i;

	for (i = 0; i < nws; i++)
		if (ws[i].root) {
			place(ws[i].root, 0, 0, W, H - !plain);
			if (ws[i].max)
				place(ws[i].max, 0, 0, W, H - !plain);
		}
	redraw = 1;
}

static struct pane *
fp(void)
{
	struct node *n = ws[cw].foc;

	return n && n->pane >= 0 ? &pn[n->pane] : 0;
}

static struct node *
split(int kind, int before)
{
	struct node *n = ws[cw].foc, *a, *b, *k;
	struct pane *o = fp();
	int i = mkpane(cw);

	if (i < 0)
		return 0;
	ws[cw].max = 0;
	if (o) {
		pn[i].src = o->src;
		pn[i].grp = o->grp;
	}
	b = mknode(0);
	b->pane = i;
	if (n->up && n->up->kind == kind) {
		b->up = n->up;
		b->w = n->w = n->w / 2;
	} else {
		a = mknode(0);
		a->pane = n->pane;
		a->up = b->up = n;
		n->kind = kind;
		n->pane = -1;
		n->kid = a;
		n = a;
	}
	if (before) {
		for (k = b->up->kid; k != n && k->next != n; k = k->next)
			;
		if (k == n)
			b->up->kid = b;
		else
			k->next = b;
		b->next = n;
	} else {
		b->next = n->next;
		n->next = b;
	}
	ws[cw].foc = b;
	layout();
	return b;
}

static void
closenode(struct node *n)
{
	struct node *u = n->up, *k;

	ws[cw].max = 0;
	if (!u) {
		rmpane(n->pane);
		n->pane = mkpane(cw);
		layout();
		return;
	}
	ws[cw].foc = nextleaf(n) == n ? 0 : prevleaf(n);
	if (u->kid == n)
		u->kid = n->next;
	else {
		for (k = u->kid; k->next != n; k = k->next)
			;
		k->next = n->next;
	}
	n->next = 0;
	rmtree(n);
	if (u->kid && !u->kid->next) {
		k = u->kid;
		u->kind = k->kind;
		u->pane = k->pane;
		u->kid = k->kid;
		if (ws[cw].foc == k)
			ws[cw].foc = u;
		free(k);
		for (k = u->kid; k; k = k->next)
			k->up = u;
	}
	if (!ws[cw].foc || ws[cw].foc->kind)
		ws[cw].foc = leaf(ws[cw].root);
	layout();
}

static struct node *
toward(struct node *n, int c)
{
	struct node *b = 0, *k = leaf(ws[cw].root), *s = k;
	int bd_ = 1 << 30, d, o;

	do {
		if (k != n) {
			if (c == 'h' || c == 'l') {
				d = c == 'h' ? n->x - (k->x + k->cols) : k->x - (n->x + n->cols);
				o = k->y + k->rows > n->y && k->y < n->y + n->rows;
			} else {
				d = c == 'k' ? n->y - (k->y + k->rows) : k->y - (n->y + n->rows);
				o = k->x + k->cols > n->x && k->x < n->x + n->cols;
			}
			if (o && d >= 0 && d < bd_) {
				bd_ = d;
				b = k;
			}
		}
		k = nextleaf(k);
	} while (k != s);
	return b;
}

static int
findsrc(const char *n)
{
	int i;

	for (i = 0; i < nsrc; i++)
		if (!strcmp(src[i].name, n))
			return i;
	return -1;
}

static int
findgrp(const char *n, int mk)
{
	int i;

	for (i = 0; i < ngrp; i++)
		if (!strcmp(grp[i].name, n))
			return i;
	if (!mk)
		return -1;
	if (ngrp == NGRP || !okname(n)) {
		say(1, "cannot create group %s", n);
		return -1;
	}
	memset(&grp[i], 0, sizeof grp[i]);
	scpy(grp[i].name, n, sizeof grp[i].name);
	grp[i].live = 1;
	grp[i].t = FOREVER;
	grp[i].speed = 1;
	grp[i].link = -1;
	grp[i].cur = grp[i].sel0 = grp[i].sel1 = grp[i].anchor = NOTIME;
	ngrp++;
	return i;
}

static void
rootstart(struct src *s)
{
	struct stat st;
	const char *c = s->spec;
	char b[LMAX];
	int fd;

	pterm(&s->p);
	if (*c != '!' && stat(c, &st) == 0 && S_ISREG(st.st_mode)) {
		fd = open(c, O_RDONLY | O_CLOEXEC);
		spinit(&s->sp, fd, 0);
		if (fd < 0) {
			s->p.dead = 1;
			s->p.status = 1 << 8;
			scpy(s->p.msg, strerror(errno), sizeof s->p.msg);
		}
		s->sp.own = 0;
		return;
	}
	if (*c != '!') {
		size_t k = 0;
		char q[LMAX / 2];
		const char *x;
		for (x = c; *x && k < sizeof q - 5; x++)
			if (*x == '\'') {
				memcpy(q + k, "'\\''", 4);
				k += 4;
			} else
				q[k++] = *x;
		q[k] = 0;
		snprintf(b, sizeof b, stat(c, &st) == 0 && S_ISDIR(st.st_mode) ? "exec radscope replay -F '%s'" : "exec radscope sub -w '%s'", q);
		c = b;
	} else
		c++;
	spinit(&s->sp, tmpspool(), 1);
	if (s->sp.fd < 0) {
		s->p.dead = 1;
		s->p.status = 1 << 8;
		scpy(s->p.msg, strerror(errno), sizeof s->p.msg);
		return;
	}
	spawn(&s->p, 0, 1, c, 0);
}

static int
addsrc(const char *name, const char *spec)
{
	struct src *s;
	char u[32];
	size_t k;
	int i = findsrc(name), j;

	if (i >= 0) {
		if (!strcmp(src[i].spec, spec))
			return i;
		say(1, "source %s exists", name);
		return -1;
	}
	if (nsrc == NSRC || !okname(name) || strlen(name) > 31 || !*spec || strlen(spec) >= LMAX - 1) {
		say(1, "cannot create source %s", name);
		return -1;
	}
	s = &src[nsrc];
	memset(s, 0, sizeof *s);
	s->up = s->same = -1;
	s->sp.fd = -1;
	s->p.in = s->p.out = s->p.err = -1;
	if (*spec == '@') {
		k = strcspn(spec + 1, " ");
		if (k < sizeof u) {
			memcpy(u, spec + 1, k);
			u[k] = 0;
			s->up = findsrc(u);
		}
		if (s->up < 0 || !spec[1 + k]) {
			say(1, "source %s: no parent or no command", name);
			return -1;
		}
		scpy(s->cmd, spec + k + 2, sizeof s->cmd);
	} else {
		for (j = 0; j < nsrc; j++)
			if (src[j].up < 0 && src[j].same < 0 && !strcmp(src[j].spec, spec))
				s->same = j;
	}
	scpy(s->name, name, sizeof s->name);
	s->spec = strdup(spec);
	nsrc++;
	if (s->up < 0 && s->same < 0)
		rootstart(s);
	return nsrc - 1;
}

static int
words(const char *s, char **v, int max)
{
	int n = 0;
	char b[4096];
	size_t k;

	while (n < max) {
		while (*s == ' ' || *s == '\t')
			s++;
		if (!*s)
			return n;
		for (k = 0; *s && *s != ' ' && *s != '\t' && k < sizeof b - 1; )
			if (*s == '\'') {
				for (s++; *s && *s != '\'' && k < sizeof b - 1; )
					b[k++] = *s++;
				if (*s != '\'')
					return -1;
				s++;
			} else if (*s == '"') {
				for (s++; *s && *s != '"' && k < sizeof b - 1; ) {
					if (*s == '\\' && s[1])
						s++;
					b[k++] = *s++;
				}
				if (*s != '"')
					return -1;
				s++;
			} else {
				if (*s == '\\' && s[1])
					s++;
				b[k++] = *s++;
			}
		b[k] = 0;
		v[n++] = strdup(b);
	}
	return n;
}

static void
wfree(char **v, int n)
{
	while (n > 0)
		free(v[--n]);
}

static void
quote(FILE *f, const char *s)
{
	if (*s && !s[strcspn(s, " \t'\"\\")]) {
		fputs(s, f);
		return;
	}
	putc('"', f);
	for (; *s; s++) {
		if (*s == '"' || *s == '\\')
			putc('\\', f);
		putc(*s, f);
	}
	putc('"', f);
}

static const char *
tsay(char *b, size_t n, int64_t t)
{
	time_t s = (time_t)(t / 1000 - (t % 1000 < 0));
	struct tm q;
	size_t k;

	if (t == NOTIME)
		return "-";
	gmtime_r(&s, &q);
	k = strftime(b, n, "%Y-%m-%d %H:%M:%S", &q);
	if (t % 1000)
		snprintf(b + k, n - k, ".%03d", (int)((t % 1000 + 1000) % 1000));
	return b;
}

static int64_t
twhen(const char *s, int g)
{
	struct tm q;
	int64_t a, b, t = NOTIME;
	double x;
	char *e;
	int m = master(g);

	span(m, &a, &b);
	if (!strcmp(s, "start"))
		return a;
	if (!strcmp(s, "end"))
		return b;
	if (!strcmp(s, "cursor"))
		return grp[m].cur;
	if (!strcmp(s, "now"))
		return curtime(m);
	if (*s == '+' || *s == '-') {
		x = strtod(s, &e);
		t = curtime(m);
		return *e || e == s || t == NOTIME ? NOTIME : t + llround(x * 1000);
	}
	x = strtod(s, &e);
	if (e != s && !strcmp(e, "%") && a != NOTIME)
		return a + llround((b - a) * x / 100);
	memset(&q, 0, sizeof q);
	e = strptime(s, "%Y-%m-%d", &q);
	if (e) {
		if (*e == 'T' || *e == ' ')
			e = strptime(e + 1, "%H:%M", &q);
		if (e && *e == ':')
			e = strptime(e, ":%S", &q);
		if (e && *e == 'Z')
			e++;
		return e && !*e ? (int64_t)timegm(&q) * 1000 : NOTIME;
	}
	return tparse(s);
}

static void
setview(struct pane *p, char **v, int n)
{
	int i;

	for (i = 0; i < p->na; i++)
		free(p->arg[i]);
	for (i = 0; i < n; i++)
		p->arg[i] = strdup(v[i]);
	p->na = n;
	p->fails = 0;
	free(p->cell);
	p->cell = 0;
	p->cc = p->cr = 0;
	isweep();
	vstart(p);
	redraw = 1;
}

extern const char *const vnames[];

static int
isview(const char *s)
{
	int i;

	for (i = 0; vnames[i]; i++)
		if (!strcmp(vnames[i], s))
			return 1;
	return 0;
}

static void
wlayout(FILE *f, struct node *n, int top)
{
	struct node *k;

	if (!top && n->w != 1)
		fprintf(f, "%.6g:", n->w);
	if (!n->kind) {
		fprintf(f, "%d", pn[n->pane].id);
		return;
	}
	fputs(n->kind == 1 ? "row(" : "col(", f);
	for (k = n->kid; k; k = k->next) {
		wlayout(f, k, 0);
		if (k->next)
			putc(',', f);
	}
	putc(')', f);
}

static int mapid[1000];

static struct node *
plist(const char **s, struct node *up, int w, int depth)
{
	struct node *n, **q;
	double x = 1;
	char *e;
	long id;

	if (isdigit((unsigned char)**s)) {
		x = strtod(*s, &e);
		if (*e == ':')
			*s = e + 1;
		else
			x = 1;
	}
	n = mknode(0);
	n->up = up;
	n->w = x;
	if (!(x > 0) || x > 1e6 || depth > 16)
		goto bad;
	if (!strncmp(*s, "row(", 4) || !strncmp(*s, "col(", 4)) {
		n->kind = **s == 'r' ? 1 : 2;
		*s += 4;
		for (q = &n->kid; ; q = &(*q)->next) {
			*q = plist(s, n, w, depth + 1);
			if (!*q)
				goto bad;
			if (**s == ',') {
				(*s)++;
				continue;
			}
			if (**s != ')')
				goto bad;
			(*s)++;
			break;
		}
		return n;
	}
	id = strtol(*s, &e, 10);
	if (e == *s || id < 1 || id >= LEN(mapid) || mapid[id] >= 0)
		goto bad;
	*s = e;
	n->pane = mkpane(w);
	if (n->pane < 0)
		goto bad;
	pn[n->pane].id = (int)id;
	mapid[id] = n->pane;
	return n;
bad:
	rmtree(n);
	return 0;
}

static int
mkws(const char *name)
{
	int i;

	for (i = 0; i < nws; i++)
		if (!strcmp(ws[i].name, name))
			return i;
	if (nws == NWS || !okname(name)) {
		say(1, "cannot create workspace %s", name);
		return -1;
	}
	memset(&ws[nws], 0, sizeof ws[nws]);
	scpy(ws[nws].name, name, sizeof ws[nws].name);
	ws[nws].root = ws[nws].foc = mknode(0);
	ws[nws].root->pane = mkpane(nws);
	if (ws[nws].root->pane < 0) {
		free(ws[nws].root);
		return -1;
	}
	return nws++;
}

static const char *const dbind[][2] = {
	{" ", "pause"}, {".", "step"}, {",", "step -1"}, {">", "speed *2"}, {"<", "speed *0.5"}, {"E", "live"}, {"B", "seek start"}, {"G", "seek cursor"},
	{"s", "select"}, {"S", "select -"}, {"H", "key h all"}, {"L", "key l all"}, {"Z", "key + all"}, {"z", "key - all"}, {"Tab", "next"}, {"BackTab", "next -1"},
	{"^L", "redraw"}, {"?", "help"}, {"^W s", "split"}, {"^W v", "vsplit"}, {"^W h", "focus h"}, {"^W j", "focus j"}, {"^W k", "focus k"}, {"^W l", "focus l"},
	{"^W H", "move h"}, {"^W J", "move j"}, {"^W K", "move k"}, {"^W L", "move l"}, {"^W c", "close"}, {"^W o", "max"}, {"^W w", "next"}, {"^W =", "equal"},
	{"^W +", "resize h +10"}, {"^W -", "resize h -10"}, {"^W >", "resize w +10"}, {"^W <", "resize w -10"},
	{"1", "workspace 1"}, {"2", "workspace 2"}, {"3", "workspace 3"}, {"4", "workspace 4"}, {"5", "workspace 5"}, {"6", "workspace 6"}, {"7", "workspace 7"},
	{"8", "workspace 8"}, {"9", "workspace 9"}, {"Left", "key h"}, {"Right", "key l"}, {"Up", "key k"}, {"Down", "key j"}
};

static const char magic[] = "# radscope layout";

static int
save(const char *path, int force)
{
	char b[64], a[32];
	FILE *f = fopen(path, "r");
	struct node *n, *s;
	int i, k, fd;
	char tmp[1100];

	if (f) {
		if (!force && (!fgets(b, sizeof b, f) || strncmp(b, magic, sizeof magic - 1))) {
			fclose(f);
			say(1, "%s exists and is not a layout; write! overwrites it", path);
			return -1;
		}
		fclose(f);
	}
	for (i = 0; i < nsrc; i++)
		if (src[i].up < 0 && src[i].spec[0] != '!' && !strcmp(src[i].spec, path)) {
			say(1, "%s is a source", path);
			return -1;
		}
	snprintf(tmp, sizeof tmp, "%s.XXXXXX", path);
	fd = mkostemp(tmp, O_CLOEXEC);
	f = fd < 0 ? 0 : fdopen(fd, "w");
	if (!f) {
		say(1, "%s: %s", path, strerror(errno));
		return -1;
	}
	fchmod(fd, 0644);
	fprintf(f, "%s\n", magic);
	for (i = 0; i < nvars; i++) {
		if (!strcmp(vars[i].k, "dir"))
			continue;
		fprintf(f, "%s %s ", strstr(vars[i].k, "{}") ? "source" : "default", vars[i].k);
		fprintf(f, "%s\n", vars[i].v);
	}
	fprintf(f, "set fps %d\nset aspect %g\n", fps, gasp);
	if (plain)
		fputs("set plain on\n", f);
	if (smode >= 0)
		fprintf(f, "set mode %s\n", mnames[smode]);
	if (sdepth >= 0)
		fprintf(f, "set depth %s\n", dnames[sdepth]);
	if (notes[0])
		fprintf(f, "set notes %s\n", notes);
	for (i = 0; i < LEN(dbind); i++) {
		for (k = 0; k < nbd && strcmp(bd[k].key, dbind[i][0]); k++)
			;
		if (k == nbd) {
			fputs("unbind ", f);
			quote(f, dbind[i][0]);
			putc('\n', f);
		}
	}
	for (i = 0; i < nbd; i++) {
		for (k = 0; k < LEN(dbind) && (strcmp(bd[i].key, dbind[k][0]) || strcmp(bd[i].cmd, dbind[k][1])); k++)
			;
		if (k < LEN(dbind))
			continue;
		fputs("bind ", f);
		quote(f, bd[i].key);
		fprintf(f, " %s\n", bd[i].cmd);
	}
	for (i = 0; i < nsrc; i++)
		fprintf(f, "source %s %s\n", src[i].name, src[i].spec);
	for (i = 0; i < ngrp; i++)
		if (grp[i].link >= 0)
			fprintf(f, "group %s follow %s %.3f\n", grp[i].name, grp[grp[i].link].name, grp[i].delta / 1000.0);
		else
			fprintf(f, "group %s\n", grp[i].name);
	for (i = 0; i < nws; i++) {
		fprintf(f, "workspace %s\nlayout ", ws[i].name);
		wlayout(f, ws[i].root, 1);
		putc('\n', f);
		for (n = s = leaf(ws[i].root); ; ) {
			struct pane *p = &pn[n->pane];
			fprintf(f, "pane %d %s %s", p->id, grp[p->grp].name, p->src < 0 ? "-" : src[p->src].name);
			for (k = 0; k < p->na; k++) {
				putc(' ', f);
				quote(f, p->arg[k]);
			}
			putc('\n', f);
			n = nextleaf(n);
			if (n == s)
				break;
		}
		fprintf(f, "focus %d\n", pn[ws[i].foc->pane].id);
		if (ws[i].max)
			fputs("max\n", f);
	}
	for (i = 0; i < ngrp; i++) {
		struct group *g = &grp[i];
		if (g->link >= 0)
			continue;
		fprintf(f, "in %s speed %g\n", g->name, g->speed);
		if (!g->live) {
			fprintf(f, "in %s seek %s\n", g->name, tfmt(a, g->t));
			fprintf(f, "in %s %s\n", g->name, g->paused ? "pause on" : "play");
		}
		if (g->cur != NOTIME)
			fprintf(f, "in %s cursor %s\n", g->name, tfmt(a, g->cur));
		if (g->sel0 != NOTIME) {
			fprintf(f, "in %s select %s", g->name, tfmt(a, g->sel0));
			fprintf(f, " %s\n", tfmt(a, g->sel1));
		}
	}
	fprintf(f, "workspace %s\n", ws[cw].name);
	k = ferror(f) || fflush(f) || fsync(fd);
	if (fclose(f) || k || rename(tmp, path)) {
		say(1, "%s: %s", path, strerror(errno));
		unlink(tmp);
		return -1;
	}
	say(0, "%s written", path);
	return 0;
}

static int
subst(const char *s, char *o, size_t n)
{
	size_t k = 0, l;
	const char *e;
	int i;

	while (*s) {
		if (s[0] == '%' && s[1] == '{' && (e = strchr(s, '}'))) {
			l = e - s - 2;
			for (i = 0; i < nvars; i++)
				if (strlen(vars[i].k) == l && !strncmp(vars[i].k, s + 2, l))
					break;
			if (i == nvars || k + strlen(vars[i].v) >= n) {
				say(1, "undefined: %.*s", (int)(l + 3), s);
				return -1;
			}
			strcpy(o + k, vars[i].v);
			k += strlen(vars[i].v);
			s = e + 1;
			continue;
		}
		if (k + 1 >= n)
			return -1;
		o[k++] = *s++;
	}
	o[k] = 0;
	return 0;
}

static int
load(const char *path)
{
	FILE *f = fopen(path, "r");
	char b[LMAX], d[2048];
	int n = 0, bad = 0;
	const char *dir;

	if (!f && !strchr(path, '/')) {
		dir = getenv("RADSCOPE_LAYOUT");
		snprintf(d, sizeof d, "%s%s/%s", dir ? dir : self, dir ? "" : "/layout", path);
		f = fopen(d, "r");
	}
	if (!f) {
		say(1, "%s: %s", path, strerror(errno));
		return -1;
	}
	while (fgets(b, sizeof b, f)) {
		n++;
		b[strcspn(b, "\n")] = 0;
		msg[0] = 0;
		if (b[strspn(b, " \t")] == '#' || !b[strspn(b, " \t")])
			continue;
		if (run(b)) {
			char m[sizeof msg];
			scpy(m, msg, sizeof m);
			say(1, "%.100s:%d: %.380s", path, n, m);
			bad = 1;
			break;
		}
	}
	fclose(f);
	return bad ? -1 : 0;
}

static void
setvar(const char *k, const char *v, int over)
{
	int i;

	for (i = 0; i < nvars && strcmp(vars[i].k, k); i++)
		;
	if (i < nvars && !over)
		return;
	if (i == LEN(vars))
		return;
	if (i == nvars) {
		vars[i].k = strdup(k);
		nvars++;
	} else
		free(vars[i].v);
	vars[i].v = strdup(v);
}

static void
setbind(const char *k, const char *c)
{
	int i;

	for (i = 0; i < nbd && strcmp(bd[i].key, k); i++)
		;
	if (i == nbd) {
		if (!c)
			return;
		bd = realloc(bd, ++nbd * sizeof *bd);
		if (!bd)
			die(EFAIL, "out of memory");
		bd[i].key = strdup(k);
		bd[i].cmd = 0;
	}
	free(bd[i].cmd);
	if (c) {
		bd[i].cmd = strdup(c);
		return;
	}
	free(bd[i].key);
	bd[i] = bd[--nbd];
}

enum {
	XBIND, XCLOSE, XCURSOR, XDEFAULT, XDETACH, XDUMP, XEQUAL, XFOCUS, XGROUP, XHELP, XIN, XKEY, XLAYOUT, XLIVE, XLOAD, XMAX, XMOVE, XNEXT,
	XNOTE, XPANE, XPAUSE, XPLAY, XQUIT, XREDRAW, XRESIZE, XRESTART, XSEEK, XSELECT, XSET, XSOURCE, XSPEED, XSPLIT, XSTEP, XSWAP, XSWEEP,
	XUNBIND, XUSE, XVIEW, XVSPLIT, XWORKSPACE, XWRITE, XWRITEF
};

static const struct {
	const char *n, *u, *d;
} cmd[] = {
	{"bind", "bind KEY COMMAND", "run a command on a key; several keys: \"^W x\""},
	{"close", "close", "remove the focused pane"},
	{"cursor", "cursor TIME|-", "set or remove the time cursor of the group"},
	{"default", "default NAME VALUE", "define %{NAME} unless given with -D"},
	{"detach", "detach FILE", "write the session and leave; `radscope ui FILE' continues it"},
	{"dump", "dump FILE", "write the screen as text"},
	{"equal", "equal", "give all panes of the workspace equal weight"},
	{"focus", "focus h|j|k|l|N", "go to the pane in this direction or with this number"},
	{"group", "group NAME [follow GROUP [SECONDS]]", "put the pane into a synchronization group, or tie the group to another"},
	{"help", "help [COMMAND|keys|views]", "explain"},
	{"in", "in GROUP COMMAND", "run a time command for another group"},
	{"key", "key KEY [all]", "send a key to the view, or to all views of the group"},
	{"layout", "layout row(WEIGHT:N,col(N,N))", "replace the panes of the workspace by empty numbered ones"},
	{"live", "live", "show everything there is, and what arrives"},
	{"load", "load FILE", "run the commands in a file"},
	{"max", "max", "enlarge the pane to the workspace, and back"},
	{"move", "move h|j|k|l", "exchange the pane with its neighbour"},
	{"next", "next [-1]", "go to the next pane"},
	{"note", "note TEXT", "append a note record at the cursor to the file `set notes'"},
	{"pane", "pane N GROUP SOURCE|- [TYPE OPTIONS]", "fill a pane made by `layout'"},
	{"pause", "pause [on]", "stop or continue the display; never the acquisition"},
	{"play", "play [SPEED]", "let the group's time run"},
	{"quit", "quit", "leave"},
	{"redraw", "redraw", "draw the screen again"},
	{"resize", "resize w|h +N|-N", "change width or height by N percent"},
	{"restart", "restart", "start a failed view and its sources again"},
	{"seek", "seek TIME|start|end|cursor|+S|-S|N%", "go to a time; everything is recomputed from the beginning"},
	{"select", "select [T0 T1|-]", "select an interval; without arguments from cursor to cursor"},
	{"set", "set mode|depth|aspect|fps|notes|plain VALUE", "change a setting; plain on: views only, q leaves"},
	{"source", "source NAME FILE|DIR|SOCKET|!COMMAND|@PARENT COMMAND", "define a stream"},
	{"speed", "speed X|*X", "replay speed relative to real time"},
	{"split", "split [COMMAND]", "new pane below; the command runs in it"},
	{"step", "step [N]", "go N records forward or, if negative, back"},
	{"swap", "swap N", "exchange the pane with pane N"},
	{"sweep", "sweep V1,V2,... [-u SOURCE{}] TYPE OPTIONS", "one pane for each value of {}"},
	{"unbind", "unbind KEY", "remove a binding"},
	{"use", "use SOURCE", "choose the stream of the pane"},
	{"view", "view TYPE [OPTIONS]", "draw in the focused pane"},
	{"vsplit", "vsplit [COMMAND]", "new pane to the right"},
	{"workspace", "workspace NAME|N", "go to a workspace, or create it"},
	{"write", "write FILE", "save the session as a layout"},
	{"write!", "write! FILE", "the same, overwriting any file"},
	{0, 0, 0}
};

static const char hkeys[] =
	"^W s, ^W v   split below, to the right          :        command line\n"
	"^W h j k l   go to a pane; Tab the next         ?        this help\n"
	"^W H J K L   exchange with the neighbour        Space    pause and continue\n"
	"^W c         close    ^W o  enlarge             . ,      one record forward, back\n"
	"^W + - > <   height, width    ^W =  equal       > <      faster, slower\n"
	"1 to 9       workspace                          E  B     live; beginning\n"
	"[ ] c        move, remove the time cursor       G        go to the cursor\n"
	"s S          mark and end, remove a selection   ^L       redraw\n"
	"H L Z z      pan and zoom all views of the group\n"
	"/            send text to the view, e.g. coordinates to a map\n"
	"Other keys go to the view: h l + - 0 j k; maps also f g p v m t n.\n"
	"On the command line: Tab completes, Up and Down go through the history,\n"
	"^R searches it, ^U deletes, Escape leaves.\n";


static void
hput(char **b, const char *fmt, ...)
{
	va_list ap;
	char l[LMAX];
	size_t n = *b ? strlen(*b) : 0;

	va_start(ap, fmt);
	vsnprintf(l, sizeof l, fmt, ap);
	va_end(ap);
	*b = realloc(*b, n + strlen(l) + 1);
	if (!*b)
		die(EFAIL, "out of memory");
	strcpy(*b + n, l);
}

static void
dohelp(const char *w)
{
	char c[LMAX], l[1024];
	FILE *f;
	int i, n = 0;

	free(help);
	help = 0;
	helpoff = 0;
	if (!w || !strcmp(w, "keys")) {
		hput(&help, "%s", hkeys);
		if (w) {
			hput(&help, "\nBindings:\n");
			for (i = 0; i < nbd; i++)
				hput(&help, "  %-8s %s\n", bd[i].key[0] == ' ' ? "Space" : bd[i].key, bd[i].cmd);
			return;
		}
		hput(&help, "\nCommands (help COMMAND, help views, help TYPE):\n");
	}
	for (i = 0; cmd[i].n; i++)
		if (!w || !strcmp(w, cmd[i].n)) {
			hput(&help, w ? "%s\n%s\n" : "  %-44s %s\n", cmd[i].u, cmd[i].d);
			n = 1;
		}
	if (!n && w && (!strcmp(w, "views") || isview(w))) {
		snprintf(c, sizeof c, "radscope view %s -h", isview(w) ? w : "");
		f = popen(c, "r");
		while (f && fgets(l, sizeof l, f))
			hput(&help, "%s", l);
		if (f)
			pclose(f);
		n = 1;
	}
	if (!n)
		say(1, "no help for %s", w);
}

static void compose(void);

static int
dump(const char *path)
{
	FILE *f = strcmp(path, "-") ? fopen(path, "wx") : stdout;

	if (!f) {
		say(1, "%s: %s", path, strerror(errno));
		return -1;
	}
	compose();
	tdump(f, scr, W, H);
	if (f != stdout && fclose(f)) {
		say(1, "%s: %s", path, strerror(errno));
		return -1;
	}
	return 0;
}

static int
note(const char *t)
{
	struct stat a, b;
	char l[LMAX], e[LMAX / 2], w[32];
	struct pane *p = fp();
	int64_t at;
	int fd, i, n;

	if (!notes[0]) {
		say(1, "no file for notes; set notes FILE");
		return -1;
	}
	at = grp[p->grp].cur != NOTIME ? grp[p->grp].cur : curtime(master(p->grp));
	if (at == NOTIME)
		at = now_ms();
	fd = open(notes, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644);
	if (fd < 0 || fstat(fd, &a)) {
		say(1, "%s: %s", notes, strerror(errno));
		return -1;
	}
	for (i = 0; i < nsrc; i++)
		if (src[i].up < 0 && src[i].sp.fd >= 0 && !src[i].sp.own && !fstat(src[i].sp.fd, &b) && a.st_dev == b.st_dev && a.st_ino == b.st_ino) {
			close(fd);
			say(1, "%s is a source and stays as it is", notes);
			return -1;
		}
	esc(e, sizeof e, t, strlen(t));
	n = snprintf(l, sizeof l, "%s\tui\tnote\t%s\n", tfmt(w, at), e);
	i = wrall(fd, l, n);
	if (close(fd) || i) {
		say(1, "%s: %s", notes, strerror(errno));
		return -1;
	}
	say(0, "noted");
	return 0;
}

static char *
repl(const char *s, const char *v)
{
	char b[LMAX];
	size_t k = 0;

	while (*s && k < sizeof b - 1)
		if (s[0] == '{' && s[1] == '}') {
			k += snprintf(b + k, sizeof b - k, "%s", v);
			k = k > sizeof b - 1 ? sizeof b - 1 : k;
			s += 2;
		} else
			b[k++] = *s++;
	b[k] = 0;
	return strdup(b);
}

static int
tmplsrc(const char *t, const char *v)
{
	char *n, *c;
	int i;

	for (i = 0; i < nvars && strcmp(vars[i].k, t); i++)
		;
	if (i == nvars) {
		say(1, "no source template %s", t);
		return -1;
	}
	n = repl(t, v);
	c = repl(vars[i].v, v);
	for (i = 0; n[i]; i++)
		n[i] = isalnum((unsigned char)n[i]) ? n[i] : '_';
	i = addsrc(n, c);
	free(n);
	free(c);
	return i;
}

static int
sweep(char **v, int n)
{
	char *val[32], *w[NARG], *t = 0;
	int nv = 0, i, j, r, c, at = 1, s, jt;
	struct node *col = ws[cw].foc, *first = 0, *row = 0, *l, **q;
	struct pane *o = fp();
	int og = o->grp, os = o->src, total = 0;

	for (t = strtok(v[0], ","); t && nv < 32; t = strtok(0, ","))
		val[nv++] = t;
	t = 0;
	if (n > 2 && !strcmp(v[1], "-u")) {
		t = v[2];
		at = 3;
	}
	if (!nv || n <= at || !isview(v[at])) {
		say(1, "usage: sweep V1,V2,... [-u SOURCE{}] TYPE OPTIONS");
		return -1;
	}
	for (i = 0; i < NPANE; i++)
		total += !pn[i].used;
	if (total + 1 < nv) {
		say(1, "too many panes");
		return -1;
	}
	ws[cw].max = 0;
	for (c = 1; c * c < nv; c++)
		;
	r = (nv + c - 1) / c;
	rmpane(col->pane);
	col->pane = -1;
	col->kind = r > 1 ? 2 : 1;
	q = &col->kid;
	for (i = 0; i < nv; i++) {
		if (r > 1 && i % c == 0) {
			row = mknode(nv - i == 1 ? 0 : 1);
			row->up = col;
			*q = row;
			q = &row->next;
		}
		if (r > 1 && !row->kind)
			l = row;
		else {
			l = mknode(0);
			l->up = r > 1 ? row : col;
			if (!l->up->kid)
				l->up->kid = l;
			else {
				struct node *k = l->up->kid;
				while (k->next)
					k = k->next;
				k->next = l;
			}
		}
		l->pane = mkpane(cw);
		pn[l->pane].grp = og;
		s = t ? tmplsrc(t, val[i]) : os;
		if (s < 0 && t)
			return (ws[cw].foc = leaf(ws[cw].root), layout(), -1);
		pn[l->pane].src = s;
		for (j = at; j < n; j++)
			w[j - at] = repl(v[j], val[i]);
		jt = n - at;
		for (j = at; j < n && strncmp(v[j], "-t", 2); j++)
			;
		if (j == n && jt < NARG - 2) {
			char qt[256];
			snprintf(qt, sizeof qt, "{} %.60s", v[at]);
			w[jt++] = strdup("-t");
			w[jt++] = repl(qt, val[i]);
		}
		setview(&pn[l->pane], w, jt);
		wfree(w, jt);
		first = first ? first : l;
	}
	if (nv == 1) {
		col->kind = 0;
		col->pane = first->pane;
		free(first);
		col->kid = 0;
		first = col;
	}
	ws[cw].foc = first;
	layout();
	return 0;
}

static int
doview(struct pane *p, char **v, int n)
{
	if (n < 1 || !isview(v[0])) {
		say(1, "no view %s", n ? v[0] : "given");
		return -1;
	}
	if (p->src < 0 && nsrc)
		p->src = 0;
	setview(p, v, n);
	return 0;
}

static int
exec1(int c, char **v, int n, const char *rest, int g)
{
	struct pane *p = fp();
	struct node *a, *b;
	int m = master(g), i, k;
	int64_t t, x, y;
	double d;
	const char *s;
	char w[64];

	switch (c) {
	case XBIND:
		if (n < 2)
			return 1;
		for (s = rest; *s && *s != ' '; s++)
			if (*s == '"')
				for (s++; *s && *s != '"'; s++)
					;
		setbind(v[0], s + strspn(s, " "));
		return 0;
	case XUNBIND:
		if (n != 1)
			return 1;
		setbind(v[0], 0);
		return 0;
	case XCLOSE:
		closenode(ws[cw].foc);
		return 0;
	case XCURSOR:
		if (n != 1)
			return 1;
		t = strcmp(v[0], "-") ? twhen(v[0], g) : NOTIME;
		if (t == NOTIME && strcmp(v[0], "-"))
			return 1;
		grp[m].cur = t;
		link_(m);
		return 0;
	case XDEFAULT:
		if (n < 2)
			return 1;
		s = rest + strcspn(rest, " \t");
		setvar(v[0], s + strspn(s, " \t"), 0);
		return 0;
	case XDETACH:
		if (n != 1)
			return 1;
		if (save(v[0], 0))
			return -1;
		stopui = 1;
		return 0;
	case XDUMP:
		return n == 1 ? dump(v[0]) : 1;
	case XEQUAL:
		for (a = b = leaf(ws[cw].root); ; ) {
			struct node *u;
			for (u = a; u; u = u->up)
				u->w = 1;
			a = nextleaf(a);
			if (a == b)
				break;
		}
		layout();
		return 0;
	case XFOCUS:
	case XMOVE:
	case XSWAP:
		if (n != 1)
			return 1;
		a = ws[cw].foc;
		b = 0;
		if (strchr("hjkl", v[0][0]) && !v[0][1] && c != XSWAP)
			b = toward(a, v[0][0]);
		else if (c != XMOVE) {
			i = atoi(v[0]);
			for (k = 0; i > 0 && i < LEN(mapid) && k < NPANE; k++)
				if (pn[k].used && pn[k].ws == cw && pn[k].id == i)
					for (b = leaf(ws[cw].root); b->pane != k; b = nextleaf(b))
						;
			if (!b)
				return (say(1, "no pane %s here", v[0]), -1);
		}
		if (!b)
			return 0;
		if (c != XFOCUS) {
			i = a->pane;
			a->pane = b->pane;
			b->pane = i;
		}
		ws[cw].foc = b;
		if (ws[cw].max)
			ws[cw].max = 0;
		layout();
		return 0;
	case XGROUP:
		if (!n)
			return 1;
		k = findgrp(v[0], 1);
		if (k < 0)
			return -1;
		if (n > 1) {
			if (n < 3 || n > 4 || strcmp(v[1], "follow"))
				return 1;
			i = findgrp(v[2], 0);
			if (i < 0 || master(i) == k)
				return (say(1, "cannot follow %s", v[2]), -1);
			grp[k].link = i;
			grp[k].delta = n > 3 ? llround(atof(v[3]) * 1000) : 0;
			rewind_(master(k));
			link_(master(k));
			return 0;
		}
		if (p && p->na && p->grp != k) {
			p->grp = k;
			isweep();
			vstart(p);
		} else if (p)
			p->grp = k;
		redraw = 1;
		return 0;
	case XHELP:
		dohelp(n ? v[0] : 0);
		redraw = 1;
		return help ? 0 : -1;
	case XKEY:
		if (n < 1 || n > 2 || (n == 2 && strcmp(v[1], "all")) || strlen(v[0]) > 200)
			return 1;
		for (i = 0; i < NPANE; i++)
			if (pn[i].used && pn[i].na && (&pn[i] == p || (n == 2 && master(pn[i].grp) == master(p->grp)))) {
				ctl(&pn[i].c, "!key\t%s", v[0]);
				pn[i].dirty = 1;
			}
		return 0;
	case XLAYOUT:
		if (n != 1)
			return 1;
		for (i = 0; i < LEN(mapid); i++)
			mapid[i] = -1;
		rmtree(ws[cw].root);
		ws[cw].max = 0;
		s = v[0];
		ws[cw].root = plist(&s, 0, cw, 0);
		if (ws[cw].root && *s) {
			rmtree(ws[cw].root);
			ws[cw].root = 0;
		}
		k = ws[cw].root != 0;
		if (!k) {
			ws[cw].root = mknode(0);
			ws[cw].root->pane = mkpane(cw);
		}
		ws[cw].foc = leaf(ws[cw].root);
		layout();
		return k ? 0 : (say(1, "bad layout near `%.40s'", s), -1);
	case XPANE:
		if (n < 3)
			return 1;
		i = atoi(v[0]);
		if (i < 1 || i >= LEN(mapid) || mapid[i] < 0 || !pn[mapid[i]].used)
			return (say(1, "no pane %s in the last layout", v[0]), -1);
		p = &pn[mapid[i]];
		p->grp = findgrp(v[1], 1);
		if (p->grp < 0)
			return (p->grp = 0, -1);
		p->src = findsrc(v[2]);
		if (p->src < 0 && strcmp(v[2], "-"))
			return (say(1, "no source %s", v[2]), -1);
		return n > 3 ? doview(p, v + 3, n - 3) : 0;
	case XLIVE:
		grp[m].paused = 0;
		settime(m, FOREVER);
		return 0;
	case XLOAD:
		return n == 1 ? load(v[0]) : 1;
	case XMAX:
		ws[cw].max = ws[cw].max ? 0 : ws[cw].foc;
		layout();
		return 0;
	case XNEXT:
		ws[cw].foc = n && v[0][0] == '-' ? prevleaf(ws[cw].foc) : nextleaf(ws[cw].foc);
		if (ws[cw].max)
			ws[cw].max = ws[cw].foc;
		layout();
		return 0;
	case XNOTE:
		return *rest ? note(rest) : 1;
	case XPAUSE:
	case XPLAY:
		if (c == XPLAY && n) {
			d = atof(v[0]);
			if (!(d > 0 && d <= 1e9))
				return 1;
			grp[m].speed = d;
		}
		k = c == XPLAY ? 0 : n ? 1 : !grp[m].paused;
		if (grp[m].live && k) {
			t = curtime(m);
			if (t == NOTIME)
				return (say(1, "nothing to pause yet"), -1);
			grp[m].live = 0;
			grp[m].t = t;
		}
		grp[m].paused = k;
		grp[m].frac = 0;
		vdirty(-1);
		return 0;
	case XQUIT:
		stopui = 1;
		return 0;
	case XREDRAW:
		free(tm.cur);
		tm.cur = 0;
		vdirty(-1);
		return 0;
	case XRESIZE:
		if (n != 2 || (v[0][0] != 'w' && v[0][0] != 'h') || !(d = atof(v[1])))
			return 1;
		for (a = ws[cw].foc; a->up && a->up->kind != (v[0][0] == 'w' ? 1 : 2); a = a->up)
			;
		if (!a->up)
			return 0;
		{
			double tot = 0, want;
			for (b = a->up->kid; b; b = b->next)
				tot += b->w;
			want = a->w / tot + d / 100;
			want = want < 0.05 ? 0.05 : want > 0.95 ? 0.95 : want;
			a->w = want * (tot - a->w) / (1 - want);
		}
		layout();
		return 0;
	case XRESTART:
		if (!p || !p->na)
			return 0;
		if (p->src >= 0) {
			struct src *r = root(p->src);
			if (failed(&r->p))
				rootstart(r);
			for (i = 0; i < NSRC; i++)
				if (ins[i].used && failed(&ins[i].p)) {
					struct spool *up = ins[i].c.sp;
					pkill_(&ins[i].p);
					istart(&ins[i]);
					ins[i].c.sp = up;
				}
			for (i = 0; i < NPANE; i++)
				if (pn[i].used && pn[i].na && &pn[i] != p && pn[i].src >= 0 && root(pn[i].src) == r)
					vstart(&pn[i]);
		}
		p->fails = 0;
		vstart(p);
		return 0;
	case XSEEK:
		if (n < 1 || n > 2)
			return 1;
		snprintf(w, sizeof w, "%s%s%s", v[0], n > 1 ? " " : "", n > 1 ? v[1] : "");
		t = twhen(w, g);
		if (t == NOTIME)
			return (say(1, "no such time: %s", w), -1);
		if (grp[m].live)
			grp[m].paused = 1;
		settime(m, t);
		return 0;
	case XSELECT:
		if (n == 1 && !strcmp(v[0], "-"))
			grp[m].sel0 = grp[m].sel1 = grp[m].anchor = NOTIME;
		else if (n == 2) {
			x = twhen(v[0], g);
			y = twhen(v[1], g);
			if (x == NOTIME || y == NOTIME)
				return 1;
			grp[m].sel0 = x < y ? x : y;
			grp[m].sel1 = x < y ? y : x;
		} else if (!n) {
			t = grp[m].cur;
			if (t == NOTIME)
				return (say(1, "set the cursor first, with [ and ]"), -1);
			if (grp[m].anchor == NOTIME) {
				grp[m].anchor = t;
				say(0, "selection starts at %s; move the cursor and repeat", tsay(w, sizeof w, t));
				return 0;
			}
			grp[m].sel0 = t < grp[m].anchor ? t : grp[m].anchor;
			grp[m].sel1 = t < grp[m].anchor ? grp[m].anchor : t;
			grp[m].anchor = NOTIME;
		} else
			return 1;
		link_(m);
		return 0;
	case XSET:
		if (n != 2)
			return 1;
		if (!strcmp(v[0], "fps") && atoi(v[1]) > 0 && atoi(v[1]) <= 60)
			fps = atoi(v[1]);
		else if (!strcmp(v[0], "plain") && (!strcmp(v[1], "on") || !strcmp(v[1], "off"))) {
			plain = v[1][1] == 'n';
			layout();
		} else if (!strcmp(v[0], "notes") && strlen(v[1]) < sizeof notes)
			scpy(notes, v[1], sizeof notes);
		else if (!strcmp(v[0], "aspect") && atof(v[1]) > 0.2 && atof(v[1]) < 10)
			gasp = atof(v[1]);
		else if (!strcmp(v[0], "mode") || !strcmp(v[0], "depth")) {
			const char **l = v[0][0] == 'm' ? mnames : dnames;
			for (i = 0; i < 4 && strcmp(l[i], v[1]); i++)
				;
			if (i == 4 && strcmp(v[1], "auto"))
				return 1;
			if (v[0][0] == 'm')
				gmode = smode = i < 4 ? i : -1;
			else
				gdepth = sdepth = i < 4 ? i : -1;
			tm.depth = gdepth < 0 ? tdepth() : gdepth;
		} else
			return 1;
		if (v[0][0] == 'a' || v[0][0] == 'm' || v[0][0] == 'd') {
			for (i = 0; i < NPANE; i++)
				if (pn[i].used && pn[i].na)
					vstart(&pn[i]);
			free(tm.cur);
			tm.cur = 0;
		}
		return 0;
	case XSOURCE:
		if (n < 2)
			return 1;
		s = rest + strcspn(rest, " \t");
		s += strspn(s, " \t");
		if (strstr(v[0], "{}")) {
			setvar(v[0], s, 1);
			return 0;
		}
		return addsrc(v[0], s) < 0 ? -1 : 0;
	case XSPEED:
		if (n != 1)
			return 1;
		d = v[0][0] == '*' ? grp[m].speed * atof(v[0] + 1) : atof(v[0]);
		if (!(d > 0))
			return 1;
		grp[m].speed = d > 1e6 ? 1e6 : d < 1e-3 ? 1e-3 : d;
		redraw = 1;
		return 0;
	case XSPLIT:
	case XVSPLIT:
		if (!split(c == XSPLIT ? 2 : 1, 0))
			return -1;
		return *rest ? run(rest) : 0;
	case XSTEP:
		k = n ? atoi(v[0]) : 1;
		if (!k)
			return 1;
		t = curtime(m);
		if (t == NOTIME)
			return 0;
		for (i = 0; i < abs(k) && i < 100000; i++) {
			x = neighbour(m, t, k);
			if (x == NOTIME)
				break;
			t = x;
		}
		grp[m].paused = 1;
		if (!grp[m].live || k < 0)
			settime(m, t);
		else {
			grp[m].live = 0;
			grp[m].t = t;
		}
		return 0;
	case XSWEEP:
		return n ? sweep(v, n) : 1;
	case XUSE:
		if (n != 1)
			return 1;
		i = findsrc(v[0]);
		if (i < 0)
			return (say(1, "no source %s", v[0]), -1);
		p->src = i;
		isweep();
		if (p->na)
			vstart(p);
		return 0;
	case XVIEW:
		return doview(p, v, n);
	case XWORKSPACE:
		if (n != 1)
			return 1;
		i = atoi(v[0]);
		if (i > 0 && !v[0][strspn(v[0], "0123456789")]) {
			if (i > nws)
				return (say(1, "no workspace %d", i), -1);
			i--;
		} else if (nws == 1 && ws[0].root->kind == 0 && !pn[ws[0].root->pane].na && !strcmp(ws[0].name, "main") && okname(v[0])) {
			scpy(ws[0].name, v[0], sizeof ws[0].name);
			i = 0;
		} else
			i = mkws(v[0]);
		if (i < 0)
			return -1;
		cw = i;
		layout();
		vdirty(-1);
		return 0;
	case XWRITE:
	case XWRITEF:
		return n == 1 ? save(v[0], c == XWRITEF) : 1;
	}
	return 1;
}

static const char *
head(const char *s, size_t n)
{
	static char b[64];

	snprintf(b, sizeof b, "%.*s", (int)(n < sizeof b ? n : sizeof b - 1), s);
	return b;
}

static int
lookup(const char *s, size_t n)
{
	static const struct { const char *a; int c; } al[] = {{"q", XQUIT}, {"w", XWRITE}, {"w!", XWRITEF}, {"sp", XSPLIT}, {"vs", XVSPLIT}, {"h", XHELP}, {"e", XLOAD}, {"v", XVIEW}};
	int i, k = -1;

	for (i = 0; i < LEN(al); i++)
		if (strlen(al[i].a) == n && !strncmp(al[i].a, s, n))
			return al[i].c;
	for (i = 0; cmd[i].n; i++)
		if (!strncmp(cmd[i].n, s, n)) {
			if (strlen(cmd[i].n) == n)
				return i;
			k = k < 0 ? i : -2;
		}
	return k;
}

static int
run(const char *line)
{
	char b[LMAX], *v[NARG];
	const char *s, *rest;
	int c, n, r, g;
	size_t k;

	if (subst(line, b, sizeof b))
		return -1;
	s = b + strspn(b, " \t:");
	if (!*s)
		return 0;
	k = strcspn(s, " \t");
	c = lookup(s, k);
	if (c < 0 && isview(head(s, k))) {
		c = XVIEW;
		rest = s;
	} else {
		if (c < 0) {
			say(1, "%s command: %.*s", c == -1 ? "unknown" : "ambiguous", (int)k, s);
			return -1;
		}
		rest = s + k + strspn(s + k, " \t");
	}
	g = fp() ? fp()->grp : 0;
	if (c == XIN) {
		k = strcspn(rest, " \t");
		g = findgrp(head(rest, k), 0);
		rest += k + strspn(rest + k, " \t");
		k = strcspn(rest, " \t");
		c = k ? lookup(rest, k) : -1;
		if (g < 0 || (c != XSEEK && c != XPAUSE && c != XPLAY && c != XLIVE && c != XCURSOR && c != XSELECT && c != XSPEED && c != XSTEP)) {
			say(1, "usage: %s", cmd[XIN].u);
			return -1;
		}
		rest += k + strspn(rest + k, " \t");
	}
	if (c == XSOURCE || c == XNOTE || c == XDEFAULT || c == XBIND) {
		char t[LMAX];
		scpy(t, rest, sizeof t);
		if (c != XBIND)
			t[strcspn(t, " \t")] = 0;
		else if (t[0] == '"')
			*(strchr(t + 1, '"') ? strchr(t + 1, '"') + 1 : t + strlen(t)) = 0;
		else
			t[strcspn(t, " \t")] = 0;
		n = c == XNOTE ? 0 : words(t, v, NARG);
		if (n == 1) {
			s = rest + strlen(t);
			s += strspn(s, " \t");
			if (*s)
				v[n++] = strdup(s);
		}
	} else if (c == XSPLIT || c == XVSPLIT)
		n = 0;
	else
		n = words(rest, v, NARG);
	if (n < 0) {
		say(1, "missing quote");
		return -1;
	}
	r = exec1(c, v, n, rest, g);
	wfree(v, n);
	if (r > 0) {
		say(1, "usage: %s", cmd[c].u);
		return -1;
	}
	return r;
}

static void
text(int x, int y, int max, uint32_t fg, uint32_t bg, const char *s)
{
	int n = 0;
	uint32_t c;

	if (y < 0 || y >= H)
		return;
	while (*s && n < max && x + n < W) {
		c = u8get(&s);
		if (c < 32)
			continue;
		if (x + n >= 0) {
			struct cell *q = &scr[y * W + x + n];
			q->cp = c;
			q->fg = fg;
			q->bg = bg;
		}
		n++;
	}
}

static const char *
gstate(struct pane *p, char *b, size_t n)
{
	struct group *g = &grp[master(p->grp)];
	struct src *r = p->src < 0 ? 0 : root(p->src);
	char s[32];

	if (!g->live && g->paused)
		scpy(s, "PAUSED", sizeof s);
	else if (!g->live)
		snprintf(s, sizeof s, "REPLAY x%g", g->speed);
	else if (!r)
		s[0] = 0;
	else if (r->sp.own && !r->p.dead && r->sp.live)
		scpy(s, "LIVE", sizeof s);
	else if (r->sp.sim)
		scpy(s, "SIM", sizeof s);
	else if (r->sp.own && !r->p.dead)
		scpy(s, "OPEN", sizeof s);
	else
		scpy(s, "RECORDED", sizeof s);
	snprintf(b, n, "%d %s%s%s ", p->id, s, ngrp > 1 ? " " : "", ngrp > 1 ? grp[p->grp].name : "");
	return b;
}

static void
dpane(struct node *n)
{
	static const struct cell none = {' ', 0, 0};
	struct pane *p = &pn[n->pane];
	struct cell *o;
	int x, y, i, l, e, foc = n == ws[cw].foc;
	char b[300];
	uint32_t bg = foc ? CFOC : CBAR;

	if (n->cols < 1 || n->rows < 1)
		return;
	for (y = 0; y < n->rows && y < p->cr; y++)
		for (x = 0; x < n->cols && x < p->cc; x++)
			scr[(n->y + y) * W + n->x + x] = p->cell[y * p->cc + x];
	if (plain) {
		if (p->na && !p->why[0])
			return;
		for (y = 0; y < n->rows; y++)
			for (x = 0; x < n->cols; x++)
				scr[(n->y + y) * W + n->x + x] = none;
		text(n->x + (n->cols > 20 ? (n->cols - 20) / 2 : 0), n->y + n->rows / 2, n->cols, 0, 0, "No reading right now");
		return;
	}
	o = xalloc((n->cols + 1) * sizeof *o);
	memcpy(o, scr + n->y * W + n->x, n->cols * sizeof *o);
	gstate(p, b, sizeof b);
	l = (int)strlen(b);
	for (e = n->cols; e > 1 && !(o[e - 1].cp == ' ' && o[e - 2].cp == ' '); e--)
		;
	e = e <= 1 ? n->cols : e;
	for (i = 0; i < n->cols; i++) {
		struct cell *q = &scr[n->y * W + n->x + i];
		if (i < l) {
			q->cp = (unsigned char)b[i];
			q->fg = CHI;
		} else if (i < e) {
			*q = o[i - l];
			q->cp = i == e - 1 && e < n->cols ? ' ' : q->cp;
		}
		q->bg = bg;
		q->cp = q->cp ? q->cp : ' ';
	}
	free(o);
	b[0] = 0;
	if (!p->na)
		scpy(b, "empty; :view TYPE, or ? for help", sizeof b);
	else if (p->why[0])
		snprintf(b, sizeof b, "view failed, %s%s", p->why, p->hold ? "; :restart" : "");
	else if (p->src < 0)
		scpy(b, "no source; :use NAME", sizeof b);
	else {
		int s;
		for (s = p->src; s >= 0; s = src[s].up) {
			struct inst *q = src[s].up >= 0 ? instof(s, &grp[p->grp]) : 0;
			struct proc *r = q ? &q->p : &real(s)->p;
			if (src[s].up >= 0 && !q)
				continue;
			if (failed(r)) {
				char w[256];
				pwhy(r, w, sizeof w);
				snprintf(b, sizeof b, "source %s failed, %.230s", src[s].name, w);
			}
		}
	}
	if (b[0] && n->rows > 1)
		text(n->x, n->y + 1, n->cols, p->na ? CERR : RGB(150, 150, 150), 0, b);
}

static void
dsep(struct node *n)
{
	struct node *k;
	int y;

	if (!n->kind)
		return;
	for (k = n->kid; k; k = k->next) {
		dsep(k);
		if (n->kind == 1 && k->next)
			for (y = n->y; y < n->y + n->rows; y++)
				text(k->x + k->cols, y, 1, CBAR, 0, gmode == MASCII || (gmode < 0 && tmode() == MASCII) ? "|" : "\342\224\202");
	}
}

static const char *
hint(void)
{
	static char b[600];
	const char *s = cl + strspn(cl, " :");
	size_t k = strcspn(s, " ");
	int c = k ? lookup(s, k) : -1, i;

	b[0] = 0;
	if (searching) {
		snprintf(b, sizeof b, "search the history: %s", sq);
		return b;
	}
	if (prompt == '/')
		return "text for the view; a map goes to LAT,LON";
	if (!k)
		return "Tab completes, ^R searches the history, Escape leaves";
	if (c >= 0 && (c == XVIEW || c == XSPLIT || c == XVSPLIT) && s[k] == ' ') {
		char t[32];
		const char *q = s + k + strspn(s + k, " ");
		if (sscanf(q, "%31s", t) == 1 && isview(t))
			return "-f fields -k key -F filter -g group -p bin -w window -c colour -t title -L x|y|xy; :help TYPE";
	}
	if (c >= 0) {
		snprintf(b, sizeof b, "%s   %s", cmd[c].u, cmd[c].d);
		return b;
	}
	for (i = 0; cmd[i].n; i++)
		if (!strncmp(cmd[i].n, s, k))
			snprintf(b + strlen(b), sizeof b - strlen(b), "%s ", cmd[i].n);
	return b[0] ? b : "no such command";
}

static void
compose(void)
{
	struct wspace *w = &ws[cw];
	struct node *n, *s;
	char b[1200], a[64];
	int i, x;
	struct pane *p = fp();

	for (i = 0; i < W * H; i++) {
		scr[i].cp = ' ';
		scr[i].fg = scr[i].bg = 0;
	}
	if (w->max)
		dpane(w->max);
	else {
		for (n = s = leaf(w->root); ; ) {
			dpane(n);
			n = nextleaf(n);
			if (n == s)
				break;
		}
		dsep(w->root);
	}
	if (help) {
		char *l = help, *e;
		int r = 0, k = 0;
		for (i = 0; i < W * (H - 1); i++) {
			scr[i].cp = ' ';
			scr[i].bg = 0;
		}
		for (; *l; l = *e ? e + 1 : e, k++) {
			e = l + strcspn(l, "\n");
			if (k >= helpoff && r < H - 2) {
				snprintf(b, sizeof b, "%.*s", (int)(e - l < (int)sizeof b - 1 ? e - l : (int)sizeof b - 1), l);
				text(1, r++, W - 1, RGB(210, 210, 210), 0, b);
			}
		}
		text(1, H - 2, W - 1, CHI, 0, "j k scroll, any other key returns");
	}
	if (plain)
		return;
	for (i = 0; i < W; i++)
		scr[(H - 1) * W + i].bg = prompt ? 0 : CBAR;
	if (prompt) {
		const char *h = hint();
		int off = cp > W - 3 ? cp - W + 3 : 0;
		if (H > 1) {
			for (i = 0; i < W; i++) {
				scr[(H - 2) * W + i].cp = ' ';
				scr[(H - 2) * W + i].bg = CBAR;
			}
			text(0, H - 2, W, CHI, CBAR, h);
		}
		snprintf(b, 2, "%c", prompt);
		text(0, H - 1, 1, 0, 0, b);
		text(1, H - 1, W - 1, 0, 0, cl + off);
		if (1 + cp - off < W) {
			scr[(H - 1) * W + 1 + cp - off].bg = RGB(200, 200, 200);
			scr[(H - 1) * W + 1 + cp - off].fg = RGB(0, 0, 0);
		}
		return;
	}
	x = 0;
	for (i = 0; i < nws; i++) {
		snprintf(b, sizeof b, " %d %s ", i + 1, ws[i].name);
		text(x, H - 1, W, i == cw ? CHI : RGB(170, 170, 170), i == cw ? CFOC : CBAR, b);
		x += (int)strlen(b);
	}
	if (msg[0]) {
		text(x + 1, H - 1, W - x - 1, msgerr ? CERR : RGB(220, 220, 220), CBAR, msg);
		return;
	}
	if (p) {
		struct group *g = &grp[master(p->grp)];
		int64_t t = curtime(master(p->grp));
		snprintf(b, sizeof b, "%s %s", grp[p->grp].name, tsay(a, sizeof a, t));
		if (g->cur != NOTIME)
			snprintf(b + strlen(b), sizeof b - strlen(b), "  cursor %s", tsay(a, sizeof a, g->cur));
		if (g->sel0 != NOTIME)
			snprintf(b + strlen(b), sizeof b - strlen(b), "  selection %g s", (g->sel1 - g->sel0) / 1000.0);
		if (keyseq[0])
			snprintf(b + strlen(b), sizeof b - strlen(b), "  %s", keyseq);
		text(x + 1, H - 1, W - x - 1, RGB(220, 220, 220), CBAR, b);
	}
}

static uint32_t
hexc(const char *s)
{
	return *s == '-' ? 0 : 0x1000000u | ((uint32_t)strtoul(s, 0, 16) & 0xffffff);
}

static void
vline(struct pane *p, char *l)
{
	char *f[8];
	int n = 0, a, b;
	int64_t t;

	if (l[0] == 'C' && p->inf) {
		for (f[n++] = l; n < 6 && (l = strchr(l, '\t')); f[n++] = l)
			*l++ = 0;
		if (n != 6)
			return;
		a = atoi(f[1]);
		b = atoi(f[2]);
		l = f[5];
		while (*l && a >= 0 && a < p->pr && b >= 0) {
			uint32_t c = u8get((const char **)&l);
			if (b < p->pc) {
				struct cell *q = &p->pend[a * p->pc + b];
				q->cp = c < 32 || (c >= 127 && c < 160) ? '?' : c;
				q->fg = hexc(f[3]);
				q->bg = hexc(f[4]);
			}
			b++;
		}
		return;
	}
	for (f[n++] = l; n < 8 && (l = strchr(l, '\t')); f[n++] = l)
		*l++ = 0;
	if (!strcmp(f[0], "F") && n == 6) {
		if (p->inf)
			ctl(&p->c, "!full");
		a = atoi(f[3]);
		b = atoi(f[4]);
		if (a < 1 || a > 1000 || b < 1 || b > 500)
			return;
		p->inf = 1;
		if (a != p->pc || b != p->pr || !p->pend) {
			free(p->pend);
			p->pend = xalloc((size_t)a * b * sizeof *p->pend);
			p->pc = a;
			p->pr = b;
		}
		if (strcmp(f[5], "full") == 0 || p->cc != a || p->cr != b)
			for (n = 0; n < a * b; n++) {
				p->pend[n].cp = ' ';
				p->pend[n].fg = p->pend[n].bg = 0;
			}
		else
			memcpy(p->pend, p->cell, (size_t)a * b * sizeof *p->pend);
	} else if (!strcmp(f[0], "E") && p->inf) {
		struct cell *c = p->cell;
		a = p->cc;
		b = p->cr;
		p->cell = p->pend;
		p->cc = p->pc;
		p->cr = p->pr;
		p->pend = c;
		p->pc = a;
		p->pr = b;
		p->inf = 0;
		p->frames++;
		if (n > 1 && atoi(f[1]) == p->seq)
			p->wait = 0;
		if (mono_us() - p->born > 60000000)
			p->fails = 0;
		redraw = 1;
	} else if (!strcmp(f[0], "T") && n == 2) {
		t = !strcmp(f[1], "-") ? NOTIME : tparse(f[1]);
		setcur(p->grp, t);
	} else if (!strcmp(f[0], "S") && n == 3) {
		int m = master(p->grp);
		grp[m].sel0 = tparse(f[1]);
		grp[m].sel1 = tparse(f[2]);
		if (grp[m].sel0 == NOTIME || grp[m].sel1 == NOTIME)
			grp[m].sel0 = grp[m].sel1 = NOTIME;
		link_(m);
	}
}

static void
vread(struct pane *p)
{
	static char b[65536];
	ssize_t n;
	int i;

	if (p->p.out < 0)
		return;
	while ((n = read(p->p.out, b, sizeof b)) > 0) {
		moved = 1;
		for (i = 0; i < n; i++)
			if (b[i] == '\n') {
				p->ln[p->nl] = 0;
				if (!p->lskip)
					vline(p, p->ln);
				p->nl = 0;
				p->lskip = 0;
			} else if (p->nl < sizeof p->ln - 1)
				p->ln[p->nl++] = b[i];
			else
				p->lskip = 1;
	}
	if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR))
		shut(&p->p.out);
}

static void
pread_(struct proc *p, struct spool *s)
{
	static char b[65536];
	ssize_t n;
	int k = 64;

	if (p->out < 0)
		return;
	while (k-- && (n = read(p->out, b, sizeof b)) > 0) {
		spadd(s, b, n);
		if (s->full) {
			pterm(p);
			snprintf(p->msg, sizeof p->msg, "spool: %s; the display is incomplete", strerror(s->full));
			p->status = 1 << 8;
			p->dead = 1;
			say(1, "%s", p->msg);
			s->ended = 1;
			return;
		}
	}
	if (k >= 0 && (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR))) {
		shut(&p->out);
		s->ended = 1;
		moved = 1;
	}
}

static int
spended(struct spool *s)
{
	return s->own ? s->ended : s->scan >= s->size;
}

static int
busy(void)
{
	int i;

	for (i = 0; i < nsrc; i++)
		if (src[i].up < 0 && src[i].same < 0 && src[i].sp.own && src[i].p.out >= 0)
			return 1;
	for (i = 0; i < NPANE; i++)
		if (pn[i].used && pn[i].na && !pn[i].hold && (pn[i].wait || pn[i].dirty || !pn[i].cell || pn[i].c.h < pn[i].c.n))
			return 1;
	return 0;
}

static void
visible(struct node *n, int on)
{
	struct pane *p;
	struct node *k;

	if (n->kind) {
		for (k = n->kid; k; k = k->next)
			visible(k, on);
		return;
	}
	p = &pn[n->pane];
	if (!on || !p->na || p->p.in < 0 || n->cols < 1 || n->rows < 1)
		return;
	if (!p->sent || p->cols != n->cols || p->rows != n->rows) {
		p->cols = n->cols;
		p->rows = n->rows;
		p->sent = 1;
		p->dirty = 1;
		ctl(&p->c, "!size\t%d\t%d", p->cols, p->rows);
	}
	if (p->dirty && !p->wait) {
		p->dirty = 0;
		p->wait = 1;
		p->asked = mono_us();
		ctl(&p->c, "!draw\t%d", ++p->seq);
	}
}

static int64_t
present(const struct spool *s, int64_t t)
{
	int64_t e = s->last == NOTIME ? NOTIME : s->last + (mono_us() - s->arr) / 1000, w = now_ms();

	if (s->sim && !s->live)
		return t != FOREVER || headless ? t : e;
	return e != NOTIME && e > w ? e : w;
}

static void
step_(void)
{
	static int64_t last;
	int64_t now = mono_us(), a, b, dt = last ? now - last : 0;
	int i, k;

	last = now;
	for (i = 0; i < nsrc; i++)
		if (src[i].up < 0 && src[i].same < 0) {
			pread_(&src[i].p, &src[i].sp);
			rderr(&src[i].p);
			if (src[i].p.out < 0 && reap(&src[i].p))
				vdirty(-1);
			for (k = 0; k < 16 && spscan(&src[i].sp); k++)
				;
		}
	for (i = 0; i < ngrp; i++) {
		struct group *g = &grp[i];
		if (g->link >= 0 || g->live || g->paused || headless)
			continue;
		g->frac += dt / 1000.0 * g->speed;
		k = g->frac >= 1;
		if (k) {
			g->t += (int64_t)g->frac;
			g->frac -= floor(g->frac);
			span(i, &a, &b);
			if (b != NOTIME && g->t >= b) {
				g->live = 1;
				g->t = FOREVER;
				say(0, "%s: end of the recording", g->name);
			}
			redraw = 1;
		}
	}
	for (i = 0; i < NSRC; i++) {
		struct inst *q = &ins[i];
		if (!q->used)
			continue;
		if (q->p.in >= 0) {
			cfill(&q->c);
			if (cflush(&q->c, q->p.in))
				shut(&q->p.in);
			else if (q->c.sp && cdone(&q->c) && spended(q->c.sp)) {
				shut(&q->p.in);
				moved = 1;
			}
		}
		pread_(&q->p, &q->sp);
		rderr(&q->p);
		if (q->p.out < 0 && reap(&q->p))
			vdirty(-1);
	}
	for (i = 0; i < NPANE; i++) {
		struct pane *p = &pn[i];
		if (!p->used || !p->na)
			continue;
		if (p->p.in >= 0) {
			int64_t off = p->c.off;
			cfill(&p->c);
			if (p->c.off != off)
				p->dirty = 1;
			if (cflush(&p->c, p->p.in))
				shut(&p->p.in);
		}
		vread(p);
		rderr(&p->p);
		if (p->wait && now - p->asked > 20000000 && !p->p.dead && p->p.pid > 0) {
			kill(-p->p.pid, SIGKILL);
			scpy(p->p.msg, "no answer for 20 s", sizeof p->p.msg);
			p->asked = now;
		}
		if (reap(&p->p)) {
			vread(p);
			pwhy(&p->p, p->why, sizeof p->why);
			shut(&p->p.in);
			p->wait = 0;
			p->fails++;
			p->hold = p->fails > 3 || (WIFEXITED(p->p.status) && WEXITSTATUS(p->p.status) == EUSE);
			p->retry = now + (headless ? 0 : 1000000);
			redraw = 1;
		}
		if (p->p.dead && !p->hold && now >= p->retry)
			vstart(p);
		if (p->src >= 0 && p->p.in >= 0 && now - p->nowsent > 500000) {
			struct src *r = root(p->src);
			int64_t t = gtime(&grp[p->grp]);
			p->nowsent = now;
			if (t == FOREVER && r->sp.own && !r->p.dead && r->sp.live && !r->sp.sim)
				t = now_ms();
			if (!strcmp(p->arg[0], "simple"))
				t = present(&r->sp, t);
			if (t != FOREVER && t != NOTIME && cdone(&p->c)) {
				char w[32];
				ctl(&p->c, "!now\t%s", tfmt(w, t));
				if (!grp[master(p->grp)].paused)
					p->dirty = 1;
			}
		}
	}
}

static void
hadd(const char *s)
{
	FILE *f;

	if (!*s || (nhist && !strcmp(hist[nhist - 1], s)))
		return;
	if (nhist == LEN(hist)) {
		free(hist[0]);
		memmove(hist, hist + 1, (LEN(hist) - 1) * sizeof *hist);
		nhist--;
	}
	hist[nhist++] = strdup(s);
	if (histf && (f = fopen(histf, "a"))) {
		fprintf(f, "%s\n", s);
		fclose(f);
	}
}

static int
cand(const char *pre, const char *c, char *com, int *n, char *all, size_t max)
{
	size_t i;

	if (strncmp(c, pre, strlen(pre)))
		return 0;
	if (!(*n)++)
		strcpy(com, c);
	else
		for (i = 0; com[i]; i++)
			if (com[i] != c[i])
				com[i] = 0;
	if (strlen(all) + strlen(c) + 2 < max) {
		strcat(all, c);
		strcat(all, " ");
	}
	return 1;
}

static void
complete(void)
{
	char pre[512], com[512] = "", all[400] = "", d[600];
	const char *s = cl + strspn(cl, " :"), *q, *base;
	int n = 0, i, c, argn = 0, st = cp;
	struct dirent *e;
	DIR *dir;

	while (st > 0 && cl[st - 1] != ' ')
		st--;
	if (cp - st >= (int)sizeof pre)
		return;
	memcpy(pre, cl + st, cp - st);
	pre[cp - st] = 0;
	while (*s && s <= cl + st) {
		c = lookup(s, strcspn(s, " "));
		if ((c == XSPLIT || c == XVSPLIT) && s + strcspn(s, " ") < cl + st)
			s += strcspn(s, " ") + strspn(s + strcspn(s, " "), " ");
		else
			break;
	}
	for (q = s; q < cl + st; q++)
		argn += *q == ' ' && q[1] != ' ';
	if (s >= cl + st) {
		for (i = 0; cmd[i].n; i++)
			cand(pre, cmd[i].n, com, &n, all, sizeof all);
		for (i = 0; vnames[i] && *pre; i++)
			cand(pre, vnames[i], com, &n, all, sizeof all);
	} else {
		c = lookup(s, strcspn(s, " "));
		if ((c == XVIEW && argn == 1) || (c == XPANE && argn == 4) || (c == XSWEEP && argn >= 2) || c == XHELP)
			for (i = 0; vnames[i]; i++)
				cand(pre, vnames[i], com, &n, all, sizeof all);
		if (c == XHELP)
			for (i = 0; cmd[i].n; i++)
				cand(pre, cmd[i].n, com, &n, all, sizeof all);
		if (c == XUSE || (c == XPANE && argn == 3))
			for (i = 0; i < nsrc; i++)
				cand(pre, src[i].name, com, &n, all, sizeof all);
		if (c == XGROUP || c == XIN || (c == XPANE && argn == 2))
			for (i = 0; i < ngrp; i++)
				cand(pre, grp[i].name, com, &n, all, sizeof all);
		if (c == XWORKSPACE)
			for (i = 0; i < nws; i++)
				cand(pre, ws[i].name, com, &n, all, sizeof all);
		if (c == XSEEK || c == XCURSOR) {
			cand(pre, "start", com, &n, all, sizeof all);
			cand(pre, "end", com, &n, all, sizeof all);
			cand(pre, "cursor", com, &n, all, sizeof all);
		}
		if (c == XSET && argn == 1) {
			static const char *o[] = {"mode", "depth", "aspect", "fps", "notes"};
			for (i = 0; i < LEN(o); i++)
				cand(pre, o[i], com, &n, all, sizeof all);
		}
		if (c == XSET && argn == 2)
			for (i = 0; i < 4; i++)
				cand(pre, strstr(s, "mode") ? mnames[i] : dnames[i], com, &n, all, sizeof all);
		if (c == XLOAD || c == XWRITE || c == XWRITEF || c == XDETACH || c == XDUMP || (c == XSOURCE && argn == 2)) {
			base = strrchr(pre, '/');
			snprintf(d, sizeof d, "%.*s", base ? (int)(base - pre + 1) : 2, base ? pre : "./");
			dir = opendir(d);
			while (dir && (e = readdir(dir))) {
				char t[1200];
				struct stat sb;
				if (e->d_name[0] == '.' && (base ? base[1] : pre[0]) != '.')
					continue;
				snprintf(t, sizeof t, "%s%s", d, e->d_name);
				i = stat(t, &sb) == 0 && S_ISDIR(sb.st_mode);
				snprintf(t, sizeof t, "%s%s%s", base ? d : "", e->d_name, i ? "/" : "");
				if (strlen(t) < sizeof com)
					cand(pre, t, com, &n, all, sizeof all);
			}
			if (dir)
				closedir(dir);
		}
	}
	if (!n) {
		say(0, "no completion");
		return;
	}
	i = (int)strlen(com) - (int)strlen(pre);
	if (n == 1 && com[strlen(com) - 1] != '/') {
		strcat(com, " ");
		i++;
	}
	if (i > 0 && cn + i < (int)sizeof cl - 1) {
		memmove(cl + cp + i, cl + cp, cn - cp + 1);
		memcpy(cl + cp, com + strlen(pre), i);
		cp += i;
		cn += i;
	}
	if (n > 1) {
		free(help);
		help = 0;
		hput(&help, "%s\n", all);
		helpoff = 0;
	}
}

static void
setcl(const char *s)
{
	scpy(cl, s, sizeof cl);
	cn = cp = (int)strlen(cl);
}

static void
hsearch_(int from)
{
	int i;

	for (i = from; i >= 0; i--)
		if (strstr(hist[i], sq)) {
			hpos = i;
			setcl(hist[i]);
			return;
		}
}

static void
pkey(const char *k)
{
	redraw = 1;
	if (help && strcmp(k, "Tab")) {
		free(help);
		help = 0;
	}
	if (searching) {
		size_t n = strlen(sq);
		if (!strcmp(k, "^R"))
			hsearch_(hpos - 1);
		else if (!strcmp(k, "BS")) {
			if (n)
				sq[n - 1] = 0;
			hsearch_(nhist - 1);
		} else if (!k[1] && n < sizeof sq - 1) {
			sq[n] = k[0];
			sq[n + 1] = 0;
			hsearch_(nhist - 1);
		} else {
			searching = 0;
			if (strcmp(k, "Enter"))
				return;
		}
		if (searching)
			return;
	}
	if (!strcmp(k, "Enter")) {
		char b[sizeof cl];
		int c = prompt;
		prompt = 0;
		scpy(b, cl, sizeof b);
		msg[0] = 0;
		if (c == '/') {
			struct pane *p = fp();
			if (p && p->na && !strchr(b, '\t')) {
				ctl(&p->c, "!key\t/%s", b);
				p->dirty = 1;
			}
			return;
		}
		hadd(b);
		run(b);
	} else if (!strcmp(k, "Esc") || !strcmp(k, "^C"))
		prompt = 0;
	else if (!strcmp(k, "BS")) {
		if (!cp) {
			prompt = cn ? prompt : 0;
			return;
		}
		cp--;
		memmove(cl + cp, cl + cp + 1, cn - cp);
		cn--;
	} else if (!strcmp(k, "Del")) {
		if (cp < cn)
			memmove(cl + cp, cl + cp + 1, cn-- - cp);
	} else if (!strcmp(k, "Left"))
		cp -= cp > 0;
	else if (!strcmp(k, "Right"))
		cp += cp < cn;
	else if (!strcmp(k, "Home") || !strcmp(k, "^A"))
		cp = 0;
	else if (!strcmp(k, "End") || !strcmp(k, "^E"))
		cp = cn;
	else if (!strcmp(k, "^U"))
		setcl("");
	else if (!strcmp(k, "^W")) {
		int s = cp;
		while (s > 0 && cl[s - 1] == ' ')
			s--;
		while (s > 0 && cl[s - 1] != ' ')
			s--;
		memmove(cl + s, cl + cp, cn - cp + 1);
		cn -= cp - s;
		cp = s;
	} else if (!strcmp(k, "Up") || !strcmp(k, "^P")) {
		if (hpos > 0)
			setcl(hist[--hpos]);
	} else if (!strcmp(k, "Down") || !strcmp(k, "^N")) {
		if (hpos < nhist)
			hpos++;
		setcl(hpos < nhist ? hist[hpos] : "");
	} else if (!strcmp(k, "^R")) {
		searching = 1;
		sq[0] = 0;
		hpos = nhist;
	} else if (!strcmp(k, "Tab"))
		complete();
	else if (!k[1] && (unsigned char)k[0] >= 32 && cn < (int)sizeof cl - 2) {
		memmove(cl + cp + 1, cl + cp, cn - cp + 1);
		cl[cp++] = k[0];
		cn++;
	}
}

static void
key(const char *k)
{
	char s[sizeof keyseq + 32];
	int i, pre = 0;
	struct pane *p;

	if (plain) {
		stopui |= !strcmp(k, "q") || !strcmp(k, "Q") || !strcmp(k, "^C");
		return;
	}
	if (prompt) {
		pkey(k);
		return;
	}
	redraw = 1;
	if (help) {
		if (!strcmp(k, "j") || !strcmp(k, "Down") || !strcmp(k, " "))
			helpoff += *k == ' ' ? H - 4 : 1;
		else if (!strcmp(k, "k") || !strcmp(k, "Up"))
			helpoff -= helpoff > 0;
		else {
			free(help);
			help = 0;
		}
		return;
	}
	msg[0] = 0;
	if (!keyseq[0] && (!strcmp(k, ":") || !strcmp(k, "/"))) {
		prompt = *k;
		setcl("");
		hpos = nhist;
		searching = 0;
		return;
	}
	snprintf(s, sizeof s, "%s%s%.20s", keyseq, keyseq[0] ? " " : "", k);
	for (i = 0; i < nbd; i++) {
		if (!strcmp(bd[i].key, s)) {
			keyseq[0] = 0;
			run(strdupa(bd[i].cmd));
			return;
		}
		pre |= !strncmp(bd[i].key, s, strlen(s)) && bd[i].key[strlen(s)] == ' ';
	}
	if (pre) {
		scpy(keyseq, s, sizeof keyseq);
		return;
	}
	if (keyseq[0]) {
		say(1, "%s is not bound", s);
		keyseq[0] = 0;
		return;
	}
	if (!strcmp(k, "^C")) {
		say(0, "type :quit to leave");
		return;
	}
	p = fp();
	if (!k[1] && p && p->na && (unsigned char)k[0] > 32) {
		ctl(&p->c, "!key\t%s", k);
		p->dirty = 1;
	}
}

static void
input(int fd)
{
	static const struct { const char *s, *k; } es[] = {
		{"[A", "Up"}, {"[B", "Down"}, {"[C", "Right"}, {"[D", "Left"}, {"OA", "Up"}, {"OB", "Down"}, {"OC", "Right"}, {"OD", "Left"}, {"[Z", "BackTab"},
		{"[H", "Home"}, {"[F", "End"}, {"OH", "Home"}, {"OF", "End"}, {"[1~", "Home"}, {"[4~", "End"}, {"[3~", "Del"}, {"[5~", "PageUp"}, {"[6~", "PageDown"},
		{"OP", "F1"}, {"OQ", "F2"}, {"OR", "F3"}, {"OS", "F4"}, {"[[A", "F1"}, {"[[B", "F2"}, {"[[C", "F3"}, {"[[D", "F4"}, {"[15~", "F5"}, {"[17~", "F6"},
		{"[18~", "F7"}, {"[19~", "F8"}, {"[20~", "F9"}, {"[21~", "F10"}
	};
	char b[512], k[8], *e;
	ssize_t n = read(fd, b, sizeof b - 1), i, j;

	if (n <= 0)
		return;
	for (i = 0; i < 8; i++) {
		struct pollfd p;
		ssize_t m;
		b[n] = 0;
		e = strrchr(b, 27);
		if (!e || (e[1] && e[1] != '[' && e[1] != 'O') || (e[1] && e[2] && e[2] != '[' && e[strlen(e) - 1] >= 64))
			break;
		p.fd = fd;
		p.events = POLLIN;
		if (n >= (ssize_t)sizeof b - 1 || poll(&p, 1, 50) <= 0 || (m = read(fd, b + n, sizeof b - 1 - n)) <= 0)
			break;
		n += m;
	}
	b[n] = 0;
	for (i = 0; i < n && !stopui; i++) {
		unsigned char c = b[i];
		if (c == 27) {
			if (i + 1 < n && (b[i + 1] == '[' || b[i + 1] == 'O')) {
				for (j = 0; j < LEN(es) && strncmp(b + i + 1, es[j].s, strlen(es[j].s)); j++)
					;
				if (j < LEN(es)) {
					i += strlen(es[j].s);
					key(es[j].k);
				} else
					for (i += 2; i < n && !(b[i] >= 64 && b[i] < 127); i++)
						;
			} else
				key("Esc");
		} else if (c == '\r' || c == '\n')
			key("Enter");
		else if (c == '\t')
			key("Tab");
		else if (c == 8 || c == 127)
			key("BS");
		else if (c < 32) {
			snprintf(k, sizeof k, "^%c", c + 64);
			key(k);
		} else {
			k[0] = c;
			k[1] = 0;
			key(k);
		}
	}
}

static void
resize(int c, int r)
{
	W = c < 4 ? 4 : c;
	H = r < 2 ? 2 : r;
	free(scr);
	scr = xalloc((size_t)W * H * sizeof *scr);
	layout();
}

static void
closeall(void)
{
	int i;

	for (i = 0; i < NPANE; i++)
		if (pn[i].used)
			pkill_(&pn[i].p);
	for (i = 0; i < NSRC; i++)
		if (ins[i].used)
			pkill_(&ins[i].p);
	for (i = 0; i < nsrc; i++)
		pterm(&src[i].p);
}

static void
addfd(struct pollfd *f, int *n, int fd, int ev)
{
	if (fd < 0)
		return;
	f[*n].fd = fd;
	f[*n].events = ev;
	f[(*n)++].revents = 0;
}

static void
wait_(int tty, int ms)
{
	struct pollfd f[NPANE * 3 + NSRC * 5 + 4];
	int n = 0, i;

	addfd(f, &n, tty, POLLIN);
	for (i = 0; i < nsrc; i++) {
		addfd(f, &n, src[i].p.out, POLLIN);
		addfd(f, &n, src[i].p.err, POLLIN);
	}
	for (i = 0; i < NSRC; i++)
		if (ins[i].used) {
			addfd(f, &n, ins[i].p.out, POLLIN);
			addfd(f, &n, ins[i].p.err, POLLIN);
			if (ins[i].c.h < ins[i].c.n)
				addfd(f, &n, ins[i].p.in, POLLOUT);
		}
	for (i = 0; i < NPANE; i++)
		if (pn[i].used) {
			addfd(f, &n, pn[i].p.out, POLLIN);
			addfd(f, &n, pn[i].p.err, POLLIN);
			if (pn[i].c.h < pn[i].c.n)
				addfd(f, &n, pn[i].p.in, POLLOUT);
		}
	poll(f, n, ms);
}

static int
console(int tty, const char *file, char **pre, int npre, int dumps, int64_t limit)
{
	int64_t drawn = 0, quiet = mono_us(), now, t0 = mono_us();
	int i, k = 0, err = 0;
	char w[256], why[400];

	signal(SIGPIPE, SIG_IGN);
	for (i = 0; i < NSRC; i++)
		ins[i].p.in = ins[i].p.out = ins[i].p.err = ins[i].sp.fd = -1;
	for (i = 0; i < LEN(dbind); i++)
		setbind(dbind[i][0], dbind[i][1]);
	for (i = 0; i < LEN(mapid); i++)
		mapid[i] = -1;
	findgrp("main", 1);
	mkws("main");
	if (headless)
		sigs();
	else {
		if (tinit(&tm, tty, gdepth < 0 ? tdepth() : gdepth, tutf8()))
			return EFAIL;
		W = tm.cols;
		H = tm.rows;
	}
	resize(W, H);
	if (file && load(file))
		err = 1;
	while (!quit && !stopui) {
		if (!headless && winch) {
			tsize(&tm);
			free(tm.cur);
			tm.cur = 0;
			resize(tm.cols, tm.rows);
		}
		moved = 0;
		step_();
		now = mono_us();
		if (moved)
			quiet = now;
		if (now - drawn >= 1000000 / fps) {
			if (ws[cw].max)
				visible(ws[cw].max, 1);
			else
				visible(ws[cw].root, 1);
			for (i = 0; i < NPANE; i++)
				if (pn[i].used && pn[i].p.in >= 0 && cflush(&pn[i].c, pn[i].p.in))
					shut(&pn[i].p.in);
			if (redraw && !headless) {
				redraw = 0;
				compose();
				tdraw(&tm, scr, W, H);
				nfr++;
			}
			drawn = now;
		}
		if (headless) {
			if (err)
				break;
			if (now - t0 > limit) {
				warn("not settled after %g s", limit / 1e6);
				err = 1;
				break;
			}
			if (now - quiet > 400000) {
				for (i = 0; i < NPANE; i++)
					if (pn[i].used && pn[i].ws != cw)
						pn[i].dirty = pn[i].wait = 0;
				if (!busy() || now - quiet > 3000000) {
					if (k == npre)
						break;
					if (run(pre[k++]))
						err = 1;
					quiet = now;
					drawn = 0;
				}
			}
		} else if (k < npre && ((!busy() && now - quiet > 200000) || now - t0 > 1000000))
			run(pre[k++]);
		wait_(headless ? -1 : tty, moved ? 1 : 1000 / fps);
		if (!headless)
			input(tty);
	}
	if (dumps && !err) {
		msg[0] = 0;
		dump("-");
	}
	why[0] = 0;
	for (i = 0; plain && i < nsrc; i++)
		if (src[i].up < 0 && src[i].same < 0 && failed(&src[i].p)) {
			pwhy(&src[i].p, w, sizeof w);
			snprintf(why, sizeof why, "source %.31s failed, %.255s", src[i].name, w);
		}
	for (i = 0; plain && i < NPANE; i++)
		if (pn[i].used && pn[i].why[0])
			snprintf(why, sizeof why, "view failed, %s", pn[i].why);
	closeall();
	if (!headless)
		tfini(&tm);
	if (why[0])
		warn("%s", why);
	if (prof)
		fprintf(stderr, "%ld frames %.3f s\n", nfr, (mono_us() - t0) / 1e6);
	return err ? EFAIL : quit && !headless ? EOK : fin();
}

static const char hui[] =
	"usage: radscope ui [options] [layout]\n"
	"console with panes; a layout is a file of commands, looked for also in layout/\n"
	"next to the program: simple station monitor laboratory survey compare\n"
	"raw custom\n"
	"  -D name=value   replace %{name} in the layout; the shipped ones use `in'\n"
	"  -c command      run a command after the layout, once it has settled, with a live source after 1 s\n"
	"                  (repeatable)\n"
	"  -r file         commands run first, default ~/.config/radscope/rc if it exists\n"
	"  -H file         keep the command history in this file\n"
	"  -m mode         ascii, half, quad, braille     -C depth  mono, 16, 256, true\n"
	"  --dump          no terminal: read all input, run the commands, write the screen\n"
	"  -P              write the number of frames and the time to standard error at the end\n"
	"  -s COLSxROWS    size with --dump, default 80x24\n"
	"  -T secs         give up with --dump after this time, default 60\n"
	"  --commands      list the commands and keys\n"
	"sources named by %{in} are a file, the directory of `log', a socket of `serve', or\n"
	"!command. Acquisition runs in its own processes; leaving the console, or killing\n"
	"it, does not touch them. The commands are described in doc/ui.md\n";

static pid_t kid;

static void
fwd(int s)
{
	if (kid > 0)
		kill(kid, s);
}

int
cui(int argc, char **argv)
{
	static const struct option lo[] = {{"dump", 0, 0, 1}, {"commands", 0, 0, 2}, {"help", 0, 0, 'h'}, {0, 0, 0, 0}};
	char *pre[64], *e, rc[1024], *home, path[4096], b[1200];
	const char *rcf = 0, *op;
	int c, npre = 0, dumps = 0, tty = -1, st, i;
	int64_t limit = 60000000;
	struct termios old;
	struct sigaction sa;
	ssize_t n;
	FILE *f;
	static const char rst[] = "\033[0m\033[?7h\033[?25h\033[?1049l";

	while ((c = getopt_long(argc, argv, "D:c:r:H:Pm:C:s:T:h", lo, 0)) != -1)
		switch (c) {
		case 1: dumps = headless = 1; break;
		case 2:
			fputs(hkeys, stdout);
			for (i = 0; cmd[i].n; i++)
				printf("%-52s %s\n", cmd[i].u, cmd[i].d);
			return fin();
		case 'D':
			e = strchr(optarg, '=');
			if (!e)
				usage(hui);
			*e = 0;
			setvar(optarg, e + 1, 1);
			break;
		case 'c': if (npre == LEN(pre)) usage(hui); pre[npre++] = optarg; break;
		case 'r': rcf = optarg; break;
		case 'H': histf = optarg; break;
		case 'P': prof = 1; break;
		case 'm':
		case 'C':
			for (i = 0; i < 4 && strcmp((c == 'm' ? mnames : dnames)[i], optarg); i++)
				;
			if (i == 4)
				usage(hui);
			if (c == 'm')
				gmode = i;
			else
				gdepth = i;
			break;
		case 's': if (sscanf(optarg, "%dx%d", &W, &H) != 2 || W < 4 || H < 2 || W > 1000 || H > 500) usage(hui); break;
		case 'T': limit = llround(num(optarg) * 1e6); break;
		case 'h': fputs(hui, stdout); return fin();
		default: usage(hui);
		}
	if (argc - optind > 1)
		usage(hui);
	if (headless) {
		gmode = gmode < 0 ? MBRAILLE : gmode;
		gdepth = gdepth < 0 ? DMONO : gdepth;
	}
	n = readlink("/proc/self/exe", self, sizeof self - 1);
	self[n > 0 ? n : 0] = 0;
	e = strrchr(self, '/');
	if (e)
		*e = 0;
	op = getenv("PATH");
	snprintf(path, sizeof path, "%s:%s", self, op ? op : "/usr/bin:/bin");
	setenv("PATH", path, 1);
	if (histf && (f = fopen(histf, "r"))) {
		const char *h = histf;
		histf = 0;
		while (fgets(b, sizeof b, f)) {
			b[strcspn(b, "\n")] = 0;
			hadd(b);
		}
		histf = h;
		fclose(f);
	}
	if (!rcf && !headless && (home = getenv("HOME"))) {
		snprintf(rc, sizeof rc, "%s/.config/radscope/rc", home);
		rcf = access(rc, R_OK) ? 0 : rc;
	}
	if (rcf) {
		memmove(pre + 1, pre, (npre < LEN(pre) - 1 ? npre : LEN(pre) - 1) * sizeof *pre);
		npre += npre < LEN(pre);
		snprintf(b, sizeof b, "load %s", rcf);
		pre[0] = b;
	}
	setvar("dir", self, 1);
	pids = mmap(0, NPID * sizeof *pids, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	if (pids == MAP_FAILED)
		die(EFAIL, "mmap: %s", strerror(errno));
	if (headless)
		return console(-1, argv[optind], pre, npre, dumps, limit);
	tty = open_tty();
	if (tty < 0 || tcgetattr(tty, &old))
		die(EFAIL, "no terminal; see --dump");
	kid = fork();
	if (kid < 0)
		die(EFAIL, "fork: %s", strerror(errno));
	if (!kid) {
		pid_t p = getppid();
		prctl(PR_SET_PDEATHSIG, SIGTERM);
		if (getppid() != p)
			_exit(EFAIL);
		exit(console(tty, argv[optind], pre, npre, 0, 0));
	}
	memset(&sa, 0, sizeof sa);
	sa.sa_handler = fwd;
	sa.sa_flags = SA_RESTART;
	sigaction(SIGTERM, &sa, 0);
	sigaction(SIGHUP, &sa, 0);
	sigaction(SIGINT, &sa, 0);
	sigaction(SIGQUIT, &sa, 0);
	while (waitpid(kid, &st, 0) < 0 && errno == EINTR)
		;
	for (i = 0; i < NPID; i++)
		if (pids[i] > 0)
			kill(-pids[i], SIGTERM);
	if (!WIFEXITED(st))
		msleep(300);
	for (i = 0; i < NPID; i++)
		if (pids[i] > 0)
			kill(-pids[i], SIGKILL);
	if (WIFEXITED(st))
		return WEXITSTATUS(st);
	wrall(tty, rst, sizeof rst - 1);
	tcsetattr(tty, TCSAFLUSH, &old);
	fprintf(stderr, "radscope ui: the console was killed by signal %d; the terminal is restored\n", WTERMSIG(st));
	return EFAIL;
}
