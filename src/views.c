/*
 * Copyright (C) 2026 Ivan Gaydardzhiev
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "views.h"
#include <getopt.h>
#include <termios.h>
#include <time.h>

#define US 1000000.0
#define LNS 4096
#define BMAX 65536

struct bin {
	double s, d, lo, hi, b, v;
	int n;
};

struct ser {
	struct bin *b;
	int n;
	int64_t k0;
};

struct samp *
vat(struct view *v, int i)
{
	return &v->s[(v->head + i) % v->cap];
}

const char *
vopt(struct view *v, const char *name)
{
	size_t l = strlen(name);
	int i;

	for (i = v->nopt - 1; i >= 0; i--)
		if (!strncmp(v->opt[i], name, l) && (v->opt[i][l] == '=' || !v->opt[i][l]))
			return v->opt[i][l] ? v->opt[i] + l + 1 : "1";
	return 0;
}

static int
intern(struct view *v, const char *s)
{
	int i;
	char b[64];

	scpy(b, s, sizeof b);
	for (i = 0; i < v->ncat; i++)
		if (!strcmp(v->cat[i], b))
			return i;
	if (v->ncat == 1024) {
		v->catlost++;
		return -1;
	}
	if (!v->cat)
		v->cat = xalloc(1024 * sizeof *v->cat);
	strcpy(v->cat[v->ncat], b);
	return v->ncat++;
}

static struct samp *
push(struct view *v)
{
	struct samp *s;
	int i, n;

	if (v->n == v->cap && v->cap < v->max) {
		n = v->cap ? v->cap * 2 : 1024;
		n = n > v->max ? v->max : n;
		s = xalloc(n * sizeof *s);
		for (i = 0; i < v->n; i++)
			s[i] = *vat(v, i);
		free(v->s);
		v->s = s;
		v->cap = n;
		v->head = 0;
	}
	if (v->n == v->cap) {
		v->head = (v->head + 1) % v->cap;
		v->n--;
		v->drop++;
	}
	s = vat(v, v->n++);
	memset(s, 0, sizeof *s);
	s->g = -1;
	return s;
}

static void
vreset(struct view *v)
{
	int i;

	v->n = v->head = 0;
	v->drop = v->seen = v->dpcs = v->noval = v->catlost = 0;
	v->ncat = 0;
	v->last = v->now = NOTIME;
	v->sim = v->live = 0;
	v->hasprev = 0;
	for (i = 0; i < LNS && v->ln; i++) {
		free(v->ln[i]);
		v->ln[i] = 0;
	}
	v->nl = v->lh = 0;
	if (v->base)
		baseinit(v->base, 60, v->learn, 86400, 0.001);
	if (v->vt->reset)
		v->vt->reset(v);
}

static void
feed(struct view *v, const struct rec *r)
{
	double x[NV], c[1], e[1], t0;
	char s[NV][64], g[1][64];
	struct samp *p;
	int i, any = 0;
	const char *m;

	v->seen++;
	if (v->last == NOTIME || r->t > v->last)
		v->last = r->t;
	if (v->now == NOTIME || r->t > v->now)
		v->now = r->t;
	if (riskey(r, "session")) {
		m = rget(r, "mode");
		if (m && !strcmp(m, "sim"))
			v->sim = 1;
		else if (m && !strcmp(m, "live"))
			v->live = 1;
	}
	if (riskey(r, "label")) {
		if (v->vf)
			vmlabel(v->vf, r);
		if (v->vflt)
			vmlabel(v->vflt, r);
		if (v->vg)
			vmlabel(v->vg, r);
		if (v->vc)
			vmlabel(v->vc, r);
		if (v->ve)
			vmlabel(v->ve, r);
	}
	v->dpcs += riskey(r, "dpc") || riskey(r, "count");
	if (v->vt->feed) {
		if ((v->key && !riskey(r, v->key)) || (v->vflt && !vmbool(v->vflt, r)))
			return;
		v->vt->feed(v, r);
		return;
	}
	if (riskey(r, "gap")) {
		t0 = rval(r, "t0");
		if (isfinite(t0) && fabs(t0) < 1e12) {
			p = push(v);
			p->kind = SGAP;
			p->t = r->t * 1000;
			p->t0 = llround(t0 * US);
		}
	}
	if (riskey(r, "pdrop") || riskey(r, "gap") || riskey(r, "session"))
		v->hasprev = 0;
	if ((v->key && !riskey(r, v->key)) || (v->vflt && !vmbool(v->vflt, r)))
		return;
	for (i = 0; i < NV; i++)
		x[i] = NAN;
	if (v->vf)
		vmexpr(v->vf, r, x, s, NV);
	for (i = 0; i < v->nf; i++)
		any |= !isnan(x[i]) || (s[i][0] && strcmp(s[i], "-"));
	if (!any) {
		v->noval++;
		if (!v->key && !v->vflt)
			return;
	}
	if (v->diff) {
		t0 = x[0];
		x[0] = v->hasprev ? t0 - v->prev : NAN;
		v->prev = t0;
		i = v->hasprev;
		v->hasprev = !isnan(t0);
		if (!i)
			return;
	}
	p = push(v);
	p->t = r->t * 1000;
	if (v->ve && vmexpr(v->ve, r, e, 0, 1) == 1 && isfinite(e[0]) && fabs(e[0]) < 1e12)
		p->t = llround(e[0] * US);
	for (i = 0; i < NV; i++) {
		p->v[i] = x[i];
		p->s[i] = i < v->nf && isnan(x[i]) && s[i][0] && strcmp(s[i], "-") ? intern(v, s[i]) : -1;
	}
	if (v->vg && vmexpr(v->vg, r, c, g, 1) == 1)
		p->g = intern(v, g[0][0] ? g[0] : "-");
	p->c = NAN;
	if (v->vc && vmexpr(v->vc, r, c, g, 1) == 1)
		p->c = c[0];
	p->b = NAN;
	if (v->base && x[0] >= 0 && x[1] > 0 && x[0] < 1e15 && x[1] < 1e18) {
		p->b = v->scale * baserate(v->base) / US;
		basefeed(v->base, (int64_t)x[0], (int64_t)x[1]);
	}
}

static int64_t
floordiv(int64_t a, int64_t b)
{
	return a >= 0 ? a / b : -((-a + b - 1) / b);
}

static int
range(struct view *v, int64_t *a, int64_t *b)
{
	int i, any = 0;
	int64_t lo = 0, hi = 0;

	for (i = 0; i < v->n; i++) {
		struct samp *s = vat(v, i);
		int64_t t = s->kind == SGAP ? s->t0 : s->t;
		if (s->kind == SGAP && !any)
			continue;
		if (!any || t < lo)
			lo = t;
		if (!any || s->t > hi)
			hi = s->t;
		any = 1;
	}
	if (!any)
		return 0;
	if (v->last != NOTIME && v->last * 1000 > hi)
		hi = v->last * 1000;
	if (v->vt->dist) {
		if (v->sel0 != NOTIME) {
			*a = v->sel0 * 1000;
			*b = v->sel1 * 1000;
			return 1;
		}
		if (v->cur != NOTIME && v->cur * 1000 < hi)
			hi = v->cur * 1000;
	}
	hi -= llround(v->off * US);
	if (v->win > 0)
		lo = hi - llround(v->win * US);
	else
		lo -= 1;
	*a = lo;
	*b = hi;
	return 1;
}

static void
mkser(struct view *v, struct ser *r, int f, int g, double per, int64_t a, int64_t b)
{
	int64_t p = llround(per * US), k;
	int i;
	struct samp *s;
	struct bin *q;

	memset(r, 0, sizeof *r);
	if (p < 1)
		p = 1;
	r->k0 = floordiv(a, p);
	k = floordiv(b, p) - r->k0 + 1;
	if (k > BMAX) {
		r->k0 += k - BMAX;
		k = BMAX;
	}
	if (k < 1)
		k = 1;
	r->n = (int)k;
	r->b = xalloc(r->n * sizeof *r->b);
	for (i = 0; i < r->n; i++)
		r->b[i].b = r->b[i].v = r->b[i].lo = r->b[i].hi = NAN;
	for (i = 0; i < v->n; i++) {
		s = vat(v, i);
		if (s->kind != SDATA || s->t <= a || s->t > b || (g >= 0 && s->g != g))
			continue;
		k = floordiv(s->t, p) - r->k0;
		if (k < 0 || k >= r->n || isnan(s->v[f]))
			continue;
		q = &r->b[k];
		if (v->scale > 0) {
			if (!(s->v[1] > 0))
				continue;
			q->s += s->v[0];
			q->d += s->v[1];
		} else {
			q->s += s->v[f];
			if (!q->n || s->v[f] < q->lo)
				q->lo = s->v[f];
			if (!q->n || s->v[f] > q->hi)
				q->hi = s->v[f];
		}
		q->b = s->b;
		q->n++;
	}
	for (i = 0; i < r->n; i++) {
		q = &r->b[i];
		if (!q->n)
			continue;
		if (v->scale > 0) {
			q->v = v->scale * q->s / q->d;
			q->lo = v->scale * plo(q->s, v->conf) / q->d;
			q->hi = v->scale * phi(q->s, v->conf) / q->d;
		} else
			q->v = q->s / q->n;
	}
}

static double
bval(struct view *v, const struct bin *b, double p)
{
	if (!b->n)
		return NAN;
	if (v->scale > 0)
		return b->d < p * US / 2 ? NAN : b->s / b->d * p * US;
	return b->v;
}

void
vsay(struct view *v, const char *s)
{
	struct fb *f = &v->fb;
	int w = f->cols - 4 > 60 ? 60 : f->cols - 4, row = f->rows / 2 - 1, n;
	const char *e, *l;

	fbclip(f, 0, 1, f->cols, f->rows - 1);
	if (w < 4)
		w = f->cols;
	row = row < 1 ? 1 : row;
	while (*s) {
		n = (int)strlen(s);
		if (n > w) {
			for (e = l = s; e - s <= w && *e; e++)
				if (*e == ' ')
					l = e;
			n = l > s ? (int)(l - s) : w;
		}
		fbtext(f, (f->cols - n) / 2, row++, CTXT, 0, "%.*s", n, s);
		s += n;
		while (*s == ' ')
			s++;
	}
}

int
vheat(struct view *v, int col, int row, int w, int h, double x)
{
	static const char ramp[] = ".:-=+*#%@";
	struct fb *f = &v->fb;
	int i, j, k;
	double c = x < 0 ? 0 : x > 1 ? 1 : x;

	if (isnan(x))
		return 0;
	if (v->depth != DMONO && f->mode != MASCII) {
		fbfill(f, col * f->sx, row * f->sy, (col + w) * f->sx - 1, (row + h) * f->sy - 1, cmap(v->cm, c));
		return 1;
	}
	k = (int)(c * 8.999);
	for (j = 0; j < h; j++)
		for (i = 0; i < w; i++)
			fbputc(f, col + i, row + j, ramp[k], cmap(v->cm, c), 0);
	return 1;
}

static void
body(struct view *v, struct plot *p)
{
	memset(p, 0, sizeof *p);
	p->f = &v->fb;
	p->x = 0;
	p->y = 1;
	p->w = v->fb.cols;
	p->h = v->fb.rows - 1;
	p->ax = v->ax;
	p->ay = v->ay;
}

static void
clipto(struct plot *p)
{
	fbclip(p->f, p->x, p->y, p->w, p->h);
}

static void
unclip(struct plot *p)
{
	fbclip(p->f, 0, 0, p->f->cols, p->f->rows);
}

static uint32_t
fcol(struct view *v, int i)
{
	static const uint32_t c[] = {RGB(86, 180, 233), RGB(230, 159, 0), RGB(0, 190, 135), RGB(240, 228, 66), RGB(204, 121, 167), RGB(213, 94, 0), RGB(180, 180, 255), RGB(170, 220, 120)};

	return v->ncols ? v->cols[i % v->ncols] : c[i % LEN(c)];
}

static void
hatch(struct view *v, struct plot *p, double x0, double x1)
{
	struct fb *f = &v->fb;
	int a = (int)floor(plx(p, x0) / f->sx), b = (int)floor(plx(p, x1) / f->sx), r;

	if (!isfinite(x0) || !isfinite(x1))
		return;
	a = a < p->x ? p->x : a;
	b = b >= p->x + p->w ? p->x + p->w - 1 : b;
	for (; a <= b; a++)
		for (r = p->y; r < p->y + p->h; r++)
			fbputc(f, a, r, v->fb.mode == MASCII ? '/' : 0x2591, CGAP, 0);
}

static void
marks(struct view *v, struct plot *p, int before)
{
	struct fb *f = &v->fb;
	double x;
	int i;
	struct samp *s;

	if (before) {
		if (v->sel0 != NOTIME)
			fbfill(f, plx(p, v->sel0 / 1000.0), p->y * f->sy, plx(p, v->sel1 / 1000.0), (p->y + p->h) * f->sy, CSEL);
		return;
	}
	for (i = 0; i < v->n; i++) {
		s = vat(v, i);
		if (s->kind == SGAP && s->t / US > p->ax.lo && s->t0 / US < p->ax.hi)
			hatch(v, p, s->t0 / US, s->t / US);
	}
	if (v->cur != NOTIME) {
		x = v->cur / 1000.0;
		if (x >= p->ax.lo && x <= p->ax.hi)
			for (i = p->y; i < p->y + p->h; i++)
				fbputc(f, (int)(plx(p, x) / f->sx), i, 0x2502, CCUR, 0);
	}
}

static const char *
ylab(struct view *v)
{
	if (v->lab[1])
		return v->lab[1];
	if (v->scale == 6e7 && v->key && !strcmp(v->key, "dpc"))
		return "CPM";
	return v->scale > 0 ? "ratio" : "";
}

static int
groups(struct view *v, int *g, int max, int64_t a, int64_t b)
{
	int i, j, n = 0;
	struct samp *s;

	for (i = 0; i < v->n; i++) {
		s = vat(v, i);
		if (s->kind != SDATA || s->g < 0 || s->t <= a || s->t > b)
			continue;
		for (j = 0; j < n && g[j] != s->g; j++)
			;
		if (j == n && n < max)
			g[n++] = s->g;
	}
	return n;
}

static const char *none = "No matching records yet.";

static void
nodata(struct view *v)
{
	char b[200];

	if (v->noval)
		snprintf(b, sizeof b, "%ld records matched but none has the requested fields (%s).", v->noval, v->f ? v->f : "");
	else if (v->seen)
		snprintf(b, sizeof b, "None of the %ld records read matches%s%s%s%s.", v->seen, v->key ? " key " : "", v->key ? v->key : "", v->flt ? " filter " : "", v->flt ? v->flt : "");
	else
		scpy(b, none, sizeof b);
	vsay(v, b);
}

static void
dstrip(struct view *v)
{
	struct fb *f = &v->fb;
	struct plot p;
	struct ser r[NV];
	int64_t a, b;
	int g[NV], ng = 0, ns, i, j, k, st = v->vt->name[0], hb = 0;
	double lo = INFINITY, hi = -INFINITY, x, y, px, py, w, y0, per;
	struct bin *q;
	char t[128];

	if (!range(v, &a, &b)) {
		nodata(v);
		return;
	}
	if (v->hasg)
		ng = groups(v, g, NV, a, b);
	ns = v->hasg ? ng : v->scale > 0 ? 1 : v->nf;
	per = v->p;
	if (!(per > 0)) {
		per = (b - a) / US / 4096;
		per = per < 0.001 ? 0.001 : per;
		for (x = 0.001; x < per; x *= 2)
			;
		per = x;
	}
	for (i = 0; i < ns; i++) {
		mkser(v, &r[i], v->hasg ? 0 : i, v->hasg ? g[i] : -1, per, a, b);
		for (j = 0; j < r[i].n; j++) {
			q = &r[i].b[j];
			if (!q->n)
				continue;
			y = v->ay.log && !(q->lo > 0) ? q->v : q->lo;
			if ((!v->ay.log || y > 0) && y < lo)
				lo = y;
			if (q->hi > hi)
				hi = q->hi;
		}
	}
	if (hi < lo)
		lo = hi = 0;
	body(v, &p);
	if (!v->fy) {
		if (!v->ay.log && (st != 's' || v->scale > 0)) {
			lo = lo > 0 ? 0 : lo;
			hi = hi < 0 ? 0 : hi;
		}
		axfit(&p.ay, lo, hi);
	}
	p.ax.time = 1;
	if (!v->fx) {
		p.ax.lo = a / US;
		p.ax.hi = b / US;
		if (p.ax.hi - p.ax.lo < 1e-3)
			p.ax.lo -= 1;
	}
	plaxes(&p, "UTC", ylab(v), CDIM);
	clipto(&p);
	marks(v, &p, 1);
	y0 = p.ay.log ? p.ay.lo : p.ay.lo > 0 ? p.ay.lo : p.ay.hi < 0 ? p.ay.hi : 0;
	for (i = 0; i < ns; i++) {
		uint32_t c = v->hasg ? (v->ncols ? fcol(v, i) : chash(v->cat[g[i]])) : fcol(v, i);
		px = py = NAN;
		for (j = 0; j < r[i].n; j++) {
			q = &r[i].b[j];
			if (!q->n) {
				if (v->p > 0)
					px = NAN;
				continue;
			}
			x = (r[i].k0 + j + 0.5) * per;
			w = (plx(&p, x + per / 2) - plx(&p, x - per / 2)) / 2 - 0.5;
			w = w < 0 ? 0 : w;
			x = plx(&p, x);
			y = ply(&p, q->v);
			if (st == 'b' && ns == 1)
				fbfill(f, x - (w > 1 ? w - 1 : w), y, x + (w > 1 ? w - 1 : w), ply(&p, y0), c);
			else if (st == 'a' || st == 'b')
				fbfill(f, x - w, y, x + w, ply(&p, y0), cdim(c, 0.6));
			else if (q->hi > q->lo && (v->scale > 0 || q->n > 1)) {
				double l = p.ay.log && !(q->lo > p.ay.lo) ? p.ay.lo : q->lo;
				if (f->mode == MBRAILLE || f->mode == MASCII || v->depth == DMONO) {
					for (y = floor(ply(&p, q->hi)); y <= ply(&p, l); y++)
						if ((int)y % 2 == 0)
							fbset(f, (int)x, (int)y, cdim(c, 0.45));
					y = ply(&p, q->v);
				} else
					fbfill(f, x - w, ply(&p, l), x + w, ply(&p, q->hi), cdim(c, 0.35));
			}
			q->d = x;
			q->s = y;
		}
		for (j = 0; j < r[i].n && st != 'b'; j++) {
			q = &r[i].b[j];
			if (!q->n) {
				if (v->p > 0)
					px = NAN;
				continue;
			}
			if (isnan(px))
				fbset(f, (int)q->d, (int)q->s, c);
			else
				fbline(f, px, py, q->d, q->s, c);
			px = q->d;
			py = q->s;
		}
		for (j = 0, k = 0; j < r[i].n && i == 0; j++) {
			q = &r[i].b[j];
			if (!q->n || isnan(q->b))
				continue;
			hb = 1;
			x = plx(&p, (r[i].k0 + j) * per);
			w = plx(&p, (r[i].k0 + j + 1) * per);
			for (y = floor(x); y <= w; y++)
				if ((int)y % (4 * f->sx) < 2 * f->sx)
					fbset(f, (int)y, (int)ply(&p, q->b), RGB(0, 190, 135));
		}
	}
	marks(v, &p, 0);
	unclip(&p);
	if (st != 's')
		snprintf(t, sizeof t, "bins %g s", per);
	else if (v->scale > 0)
		snprintf(t, sizeof t, "bins %g s, band %g%%", per, v->conf * 100);
	else
		snprintf(t, sizeof t, "bins %g s, mean and range", per);
	k = fbtext(f, p.x + (int)strlen(ylab(v)) + 1, p.y, CDIM, 0, "%s", t) + p.x + (int)strlen(ylab(v)) + 2;
	if (hb && v->base) {
		x = v->scale * baserate(v->base) / US;
		k += 1 + fbtext(f, k, p.y, RGB(0, 190, 135), 0, "-- baseline %.1f %s", x, bstates[v->base->st]);
	}
	for (i = 0; i < ns && (ns > 1 || v->hasg); i++)
		if (v->hasg)
			k += 1 + fbtext(f, k, p.y, v->ncols ? fcol(v, i) : chash(v->cat[g[i]]), 0, "%s", v->cat[g[i]]);
		else
			k += 1 + fbtext(f, k, p.y, fcol(v, i), 0, "f%d", i + 1);
	for (i = 0; i < ns; i++)
		free(r[i].b);
}

struct tot {
	double s, d, c;
	int g, n;
};

static int
totcmp(const void *a, const void *b)
{
	const struct tot *x = a, *y = b;

	return x->s != y->s ? (x->s < y->s) - (x->s > y->s) : x->g - y->g;
}

static struct tot *
totals(struct view *v, int *n, double *sum, int last)
{
	struct tot *t = xalloc(1024 * sizeof *t);
	int64_t a, b;
	int i, m = 0;
	struct samp *s;

	*n = 0;
	*sum = 0;
	if (!range(v, &a, &b))
		return t;
	for (i = 0; i < 1024; i++)
		t[i].g = i;
	for (i = 0; i < v->n; i++) {
		s = vat(v, i);
		if (s->kind != SDATA || s->g < 0 || s->t <= a || s->t > b || !isfinite(s->v[0]))
			continue;
		if (last)
			t[s->g].s = 0;
		t[s->g].s += s->v[0];
		t[s->g].d += isnan(s->v[1]) ? 0 : s->v[1];
		t[s->g].c = s->c;
		t[s->g].n++;
	}
	for (i = 0; i < v->ncat; i++)
		if (t[i].n) {
			if (v->scale > 0)
				t[i].s = t[i].d > 0 ? v->scale * t[i].s / t[i].d : 0;
			t[m++] = t[i];
		}
	qsort(t, m, sizeof *t, totcmp);
	for (i = 0; i < m; i++)
		*sum += t[i].s > 0 ? t[i].s : 0;
	*n = m;
	return t;
}

static void
dbar(struct view *v)
{
	struct fb *f = &v->fb;
	struct tot *t;
	int n, i, w = 0, l, bw;
	double sum, hi = 0;

	if (!v->hasg) {
		dstrip(v);
		return;
	}
	t = totals(v, &n, &sum, vopt(v, "last") != 0);
	if (!n)
		nodata(v);
	for (i = 0; i < n && i < f->rows - 1; i++) {
		l = (int)strlen(v->cat[t[i].g]);
		w = l > w ? l : w;
		hi = fabs(t[i].s) > hi ? fabs(t[i].s) : hi;
	}
	w = w > f->cols / 3 ? f->cols / 3 : w;
	bw = f->cols - w - 13;
	if (v->fy)
		hi = v->ay.hi;
	for (i = 0; i < n && i < f->rows - 1; i++) {
		if (i == f->rows - 2 && n > f->rows - 1) {
			fbtext(f, 0, f->rows - 1, CDIM, 0, "and %d more", n - i);
			break;
		}
		fbtext(f, 0, i + 1, CTXT, 0, "%.*s", w, v->cat[t[i].g]);
		fbtext(f, w + 1, i + 1, CTXT, 0, "%10.5g", t[i].s);
		l = hi > 0 && bw > 0 ? (int)(fabs(t[i].s) / hi * bw + 0.5) : 0;
		for (l = l > bw ? bw : l; l > 0; l--)
			fbputc(f, w + 11 + l, i + 1, f->mode == MASCII ? '#' : 0x2588, v->ncols ? fcol(v, 0) : chash(v->cat[t[i].g]), 0);
	}
	free(t);
}

static void
dnum(struct view *v)
{
	static const char *dig = "0123456789.-";
	static const unsigned short pat[] = {0x7b6f, 0x2c97, 0x73e7, 0x73cf, 0x5bc9, 0x79cf, 0x79ef, 0x7249, 0x7bef, 0x7bcf, 0x0002, 0x01c0};
	struct fb *f = &v->fb;
	int64_t a, b;
	int i, j, k, x, sc, n = 0, w, row;
	double s = 0, d = 0, val = NAN, lo = NAN, hi = NAN;
	char t[64];
	const char *q;
	struct samp *p;

	if (!range(v, &a, &b)) {
		nodata(v);
		return;
	}
	for (i = 0; i < v->n; i++) {
		p = vat(v, i);
		if (p->kind != SDATA || p->t <= a || p->t > b || isnan(p->v[0]) || (v->scale > 0 && !(p->v[1] > 0)))
			continue;
		n++;
		s += p->v[0];
		d += p->v[1];
		val = p->v[0];
		lo = n == 1 || val < lo ? val : lo;
		hi = n == 1 || val > hi ? val : hi;
	}
	if (!n) {
		vsay(v, "No measurement in this period. This is not a zero reading.");
		return;
	}
	if (v->scale > 0) {
		val = v->scale * s / d;
		lo = v->scale * plo(s, v->conf) / d;
		hi = v->scale * phi(s, v->conf) / d;
	}
	snprintf(t, sizeof t, fabs(val) < 1000 ? "%.1f" : "%.0f", val);
	w = (int)strlen(t) * 4;
	sc = f->w / f->sx / (w + 1);
	sc = sc > (f->rows - 5) / 3 ? (f->rows - 5) / 3 : sc;
	row = 1;
	if (sc < 1)
		fbtext(f, 1, row++, CTXT, 0, "%s %s", t, ylab(v));
	else {
		int sx = sc * f->sx, sy = sc * f->sy / 2;
		x = f->sx;
		for (i = 0; t[i]; i++) {
			q = strchr(dig, t[i]);
			if (q)
				for (j = 0; j < 5; j++)
					for (k = 0; k < 3; k++)
						if (pat[q - dig] >> (14 - j * 3 - k) & 1)
							fbfill(f, x + k * sx, f->sy + j * sy, x + (k + 1) * sx - 1, f->sy + (j + 1) * sy - 1, fcol(v, 0));
			x += 4 * sx;
		}
		row += (5 * sc + 1) / 2 + 1;
		fbtext(f, x / f->sx, 1, CTXT, 0, "%s", ylab(v));
	}
	if (v->scale > 0) {
		fbtext(f, 1, row++, CTXT, 0, "%.1f to %.1f (%g%% counting interval)", lo, hi, v->conf * 100);
		fbtext(f, 1, row++, CDIM, 0, "%.0f in %.1f s", s, d / US);
		if (v->base) {
			int q2 = verdict(s, d, v->base->n, v->base->us, 0.001);
			if (v->base->st == BLEARN)
				fbtext(f, 1, row++, RGB(200, 200, 200), 0, "insufficient: background still being learned");
			else
				fbtext(f, 1, row++, q2 == VEL ? RGB(240, 140, 60) : q2 == VBG ? RGB(0, 190, 135) : RGB(200, 200, 200), 0, "%s, measured background %.1f %s", verds[q2], v->scale * baserate(v->base) / US, bstates[v->base->st]);
		}
	} else
		fbtext(f, 1, row++, CTXT, 0, "newest of %d; range %.5g to %.5g", n, lo, hi);
}

static void
dhist(struct view *v)
{
	struct fb *f = &v->fb;
	struct plot p;
	struct ser r;
	int64_t a, b;
	double *x, *h, lo = INFINITY, hi = -INFINITY, w, m = 0, s2 = 0, top = 0, e, pe, pp = NAN, px = NAN;
	int i, n = 0, nb, dist = v->dist, k;
	struct samp *q;
	long part = 0;
	static const char *dn[] = {"none", "Poisson", "exponential", "normal"};

	if (!range(v, &a, &b)) {
		if (v->diff && v->dpcs)
			vsay(v, "This stream has cumulative counts only. Intervals between pulses were not measured and cannot be derived from it.");
		else
			nodata(v);
		return;
	}
	if (v->scale > 0) {
		mkser(v, &r, 0, -1, v->p, a, b);
		x = xalloc((r.n + 1) * sizeof *x);
		for (i = 0; i < r.n; i++)
			if (r.b[i].n) {
				if (fabs(r.b[i].d / (v->p * US) - 1) <= 0.05)
					x[n++] = r.b[i].s;
				else
					part++;
			}
		free(r.b);
	} else {
		x = xalloc((v->n + 1) * sizeof *x);
		for (i = 0; i < v->n; i++) {
			q = vat(v, i);
			if (q->kind == SDATA && q->t > a && q->t <= b && isfinite(q->v[0]))
				x[n++] = q->v[0];
		}
	}
	if (!n) {
		vsay(v, part ? "No complete interval in this period: every bin is shorter or longer than the requested length by more than 5 %." : "No matching values in this period.");
		free(x);
		return;
	}
	for (i = 0; i < n; i++) {
		lo = x[i] < lo ? x[i] : lo;
		hi = x[i] > hi ? x[i] : hi;
		m += x[i];
	}
	m /= n;
	for (i = 0; i < n; i++)
		s2 += (x[i] - m) * (x[i] - m);
	s2 = n > 1 ? s2 / (n - 1) : NAN;
	body(v, &p);
	if (dist == 1) {
		lo = floor(lo < m - 3 * sqrt(m) ? lo : m - 3 * sqrt(m));
		lo = lo < 0 ? 0 : lo;
		hi = ceil(hi > m + 4 * sqrt(m) ? hi : m + 4 * sqrt(m));
		w = ceil((hi - lo + 1) / (v->nb ? v->nb : 200));
		lo -= 0.5;
		nb = (int)ceil((hi + 0.5 - lo) / w);
	} else {
		if (v->fx) {
			lo = v->ax.lo;
			hi = v->ax.hi;
		} else if (dist == 2)
			lo = 0;
		if (!(hi > lo)) {
			lo -= 0.5;
			hi += 0.5;
		}
		nb = v->nb ? v->nb : 40;
		w = (hi - lo) / nb;
	}
	nb = nb < 1 ? 1 : nb > 4096 ? 4096 : nb;
	h = xalloc(nb * sizeof *h);
	for (i = 0; i < n; i++) {
		e = (x[i] - lo) / w;
		if (x[i] == hi && dist != 1)
			e = nb - 1;
		if (e >= 0 && e < nb)
			h[(int)e]++;
	}
	if (!v->fx) {
		p.ax.log = 0;
		p.ax.lo = lo;
		p.ax.hi = lo + nb * w;
	}
	for (i = 0; i < nb; i++)
		top = h[i] > top ? h[i] : top;
	if (!v->fy) {
		if (p.ay.log)
			axfit(&p.ay, 0.5, top * 1.5);
		else
			axfit(&p.ay, 0, top * 1.15);
	}
	plaxes(&p, v->lab[0] ? v->lab[0] : v->scale > 0 ? "counts per interval" : 0, v->lab[1] ? v->lab[1] : "number", CDIM);
	clipto(&p);
	for (i = 0; i < nb; i++)
		if (h[i] > 0)
			fbfill(f, plx(&p, lo + i * w), ply(&p, h[i]), plx(&p, lo + (i + 1) * w) - 1, (p.y + p.h) * f->sy, cdim(fcol(v, 0), 0.7));
	for (i = 0; i < nb && dist; i++) {
		double l = lo + i * w, u = l + w;
		if (dist == 1) {
			k = (int)ceil(l);
			for (e = 0; k < u; k++)
				e += n * ppmf(k, m);
		} else if (dist == 2)
			e = m > 0 ? n * (exp(-(l > 0 ? l : 0) / m) - exp(-(u > 0 ? u : 0) / m)) : 0;
		else
			e = s2 > 0 ? n * (normsf((l - m) / sqrt(s2)) - normsf((u - m) / sqrt(s2))) : 0;
		pe = ply(&p, p.ay.log && e < p.ay.lo ? p.ay.lo : e);
		fbline(f, plx(&p, l), pe, plx(&p, u), pe, RGB(240, 160, 40));
		if (!isnan(pp))
			fbline(f, px, pp, px, pe, RGB(240, 160, 40));
		pp = pe;
		px = plx(&p, u);
	}
	unclip(&p);
	k = p.x + 8;
	if (v->scale > 0)
		k += fbtext(f, k, p.y, CDIM, 0, "%d of %g s", n, v->p) + 1;
	else
		k += fbtext(f, k, p.y, CDIM, 0, "n %d", n) + 1;
	k += fbtext(f, k, p.y, CDIM, 0, "mean %.4g var %.4g", m, s2) + 1;
	if (part)
		k += fbtext(f, k, p.y, CDIM, 0, "%ld incomplete left out", part) + 1;
	if (dist)
		fbtext(f, k, p.y, RGB(240, 160, 40), 0, "- %s", dn[dist]);
	free(h);
	free(x);
}

static void
xyrange(struct view *v, struct plot *p, int64_t a, int64_t b)
{
	double l[2] = {INFINITY, INFINITY}, h[2] = {-INFINITY, -INFINITY}, d;
	struct axis *ax[2];
	int i, j, lg;

	ax[0] = &p->ax;
	ax[1] = &p->ay;
	for (i = 0; i < v->n; i++) {
		struct samp *s = vat(v, i);
		if (s->kind != SDATA || s->t <= a || s->t > b || !isfinite(s->v[0]) || !isfinite(s->v[1]))
			continue;
		for (j = 0; j < 2; j++) {
			if (ax[j]->log && !(s->v[j] > 0))
				continue;
			l[j] = s->v[j] < l[j] ? s->v[j] : l[j];
			h[j] = s->v[j] > h[j] ? s->v[j] : h[j];
		}
	}
	for (j = 0; j < 2; j++)
		if (!(j ? v->fy : v->fx)) {
			lg = ax[j]->log;
			d = lg ? 0 : (h[j] - l[j]) * 0.02;
			axfit(ax[j], l[j] - d, h[j] + d);
		}
}

static void
dscatter(struct view *v)
{
	struct fb *f = &v->fb;
	struct plot p;
	int64_t a, b;
	int i, n = 0, dens = v->vt->name[0] == 'd', nb = v->nb ? v->nb : 24, x, y;
	double *h = 0, top = 0, cl = INFINITY, ch = -INFINITY;
	struct samp *s;

	if (v->nf < 2) {
		vsay(v, "This view needs two fields: -f x,y");
		return;
	}
	if (!range(v, &a, &b)) {
		nodata(v);
		return;
	}
	body(v, &p);
	xyrange(v, &p, a, b);
	plaxes(&p, v->lab[0], v->lab[1], CDIM);
	clipto(&p);
	if (dens)
		h = xalloc(nb * nb * sizeof *h);
	for (i = 0; i < v->n && v->vc; i++) {
		s = vat(v, i);
		if (s->kind == SDATA && isfinite(s->c)) {
			cl = s->c < cl ? s->c : cl;
			ch = s->c > ch ? s->c : ch;
		}
	}
	for (i = 0; i < v->n; i++) {
		s = vat(v, i);
		if (s->kind != SDATA || s->t <= a || s->t > b || !isfinite(s->v[0]) || !isfinite(s->v[1]))
			continue;
		if ((p.ax.log && !(s->v[0] > 0)) || (p.ay.log && !(s->v[1] > 0)))
			continue;
		n++;
		if (dens) {
			double u = axpos(&p.ax, s->v[0]) * nb, w = axpos(&p.ay, s->v[1]) * nb;
			x = u == nb ? nb - 1 : (int)floor(u);
			y = w == nb ? nb - 1 : (int)floor(w);
			if (x >= 0 && y >= 0 && x < nb && y < nb && ++h[y * nb + x] > top)
				top = h[y * nb + x];
			continue;
		}
		{
			uint32_t c = v->vc ? cmap(v->cm, ch > cl ? (s->c - cl) / (ch - cl) : 0.5) : s->g >= 0 ? chash(v->cat[s->g]) : fcol(v, 0);
			fbset(f, (int)floor(plx(&p, s->v[0])), (int)floor(ply(&p, s->v[1])), c);
		}
	}
	if (dens)
		for (y = 0; y < p.h; y++)
			for (x = 0; x < p.w; x++) {
				int bx = (int)((x + 0.5) * nb / p.w), by = nb - 1 - (int)((y + 0.5) * nb / p.h);
				if (h[by * nb + bx] > 0)
					vheat(v, p.x + x, p.y + y, 1, 1, log(1 + h[by * nb + bx]) / log(1 + top));
			}
	unclip(&p);
	fbtext(f, p.x + 8, p.y, CDIM, 0, dens ? "n %d, %d x %d bins, colour log(count), top %g" : "n %d", n, nb, nb, top);
	free(h);
}

static const char *notimes = "This stream has cumulative counts only: how many pulses occurred between two readings, not when. Individual pulses cannot be shown. Use strip, hist or heat, or a source with pulse timestamps.";

static void
drain(struct view *v)
{
	struct fb *f = &v->fb;
	struct plot p;
	int64_t a, b, prev = NOTIME;
	double win = v->win > 0 ? v->win : 60, y, d;
	int i, n = 0, gx = v->f != 0;
	struct samp *s;

	if (!range(v, &a, &b) || v->n == 0) {
		v->dpcs ? vsay(v, notimes) : nodata(v);
		return;
	}
	a = b - llround(win * US);
	body(v, &p);
	if (gx && !v->fx) {
		double lo = INFINITY, hi = -INFINITY;
		for (i = 0; i < v->n; i++) {
			s = vat(v, i);
			if (s->kind == SDATA && isfinite(s->v[0])) {
				lo = s->v[0] < lo ? s->v[0] : lo;
				hi = s->v[0] > hi ? s->v[0] : hi;
			}
		}
		axfit(&p.ax, lo, hi);
	} else if (!v->fx) {
		p.ax.log = 1;
		p.ax.lo = 1e-4;
		p.ax.hi = 100;
	}
	p.ay.lo = win;
	p.ay.hi = 0;
	p.ay.log = 0;
	{
		struct axis k = {0, 0, 0, 0};
		double t[16];
		char l[32];
		int m;
		k.hi = win;
		if (p.w > 12) {
			p.x += 6;
			p.w -= 6;
		}
		p.h -= p.h > 3;
		m = axticks(&k, t, p.h / 4 < 1 ? 1 : p.h / 4 > 12 ? 12 : p.h / 4);
		for (i = 0; i < m; i++) {
			axlabel(&k, t[i], l, sizeof l);
			fbtext(f, 0, (int)((p.y * f->sy + t[i] / win * (p.h * f->sy - 1)) / f->sy), CDIM, 0, "%4ss", l);
		}
		m = axticks(&p.ax, t, p.w / 9 < 1 ? 1 : p.w / 9 > 14 ? 14 : p.w / 9);
		for (i = 0; i < m; i++) {
			axlabel(&p.ax, t[i], l, sizeof l);
			y = plx(&p, t[i]) / f->sx - (double)strlen(l) / 2;
			if (y >= p.x && y + strlen(l) <= p.x + p.w)
				fbtext(f, (int)y, p.y + p.h, CDIM, 0, "%s", l);
		}
	}
	clipto(&p);
	for (i = 0; i < v->n; i++) {
		s = vat(v, i);
		if (s->kind != SDATA) {
			prev = NOTIME;
			continue;
		}
		if (s->t > a && s->t <= b) {
			y = p.y * f->sy + (b - s->t) / US / win * (p.h * f->sy - 1) + 0.5;
			d = gx ? s->v[0] : prev != NOTIME ? (s->t - prev) / US : NAN;
			if (!gx && d < p.ax.lo)
				d = p.ax.lo;
			if (isfinite(d)) {
				uint32_t c = cdim(s->g >= 0 ? chash(v->cat[s->g]) : fcol(v, 0), 1 - 0.6 * (b - s->t) / US / win);
				fbset(f, (int)plx(&p, d), (int)y, c);
				if (f->sy > 2)
					fbset(f, (int)plx(&p, d), (int)y - 1, c);
			}
			n++;
		}
		prev = s->t;
	}
	unclip(&p);
	fbtext(f, p.x, p.y, CDIM, 0, gx ? "%d events in %g s, newest on top" : "%d events in %g s; down: age, across: seconds since the event before", n, win);
}

static void
draster(struct view *v)
{
	struct fb *f = &v->fb;
	struct plot p;
	int64_t a, b, per = llround(v->p * US), k1, k;
	int i, n = 0, g[256], ng = 0, rows, j, y;
	struct samp *s;

	if (!range(v, &a, &b)) {
		v->dpcs ? vsay(v, notimes) : nodata(v);
		return;
	}
	body(v, &p);
	if (v->hasg) {
		ng = groups(v, g, 256, a, b);
		p.ax.time = 1;
		p.ax.lo = a / US;
		p.ax.hi = b / US;
		rows = ng < 1 ? 1 : ng;
		p.ay.lo = 0;
		p.ay.hi = rows;
		p.x += 12;
		p.w -= 12;
		p.h--;
		for (i = 0; i < ng && i < p.h; i++)
			fbtext(f, 0, p.y + i * p.h / (ng > p.h ? p.h : ng), chash(v->cat[g[i]]), 0, "%.11s", v->cat[g[i]]);
		{
			struct plot q = p;
			q.h = 1;
			q.y = p.y + p.h - 1;
			p.ax = q.ax;
		}
		{
			double t[16];
			char l[32];
			int m = axticks(&p.ax, t, p.w / 12 < 1 ? 1 : p.w / 12 > 15 ? 15 : p.w / 12);
			for (i = 0; i < m; i++) {
				axlabel(&p.ax, t[i], l, sizeof l);
				fbtext(f, (int)(plx(&p, t[i]) / f->sx) - (int)strlen(l) / 2, p.y + p.h, CDIM, 0, "%s", l);
			}
		}
		clipto(&p);
		for (i = 0; i < v->n; i++) {
			s = vat(v, i);
			if (s->kind != SDATA || s->t <= a || s->t > b || s->g < 0)
				continue;
			for (j = 0; j < ng && g[j] != s->g; j++)
				;
			if (j == ng || j >= p.h)
				continue;
			y = (p.y + j * p.h / (ng > p.h ? p.h : ng)) * f->sy;
			fbline(f, plx(&p, s->t / US), y, plx(&p, s->t / US), y + f->sy - 1, chash(v->cat[s->g]));
			n++;
		}
		marks(v, &p, 0);
		unclip(&p);
		return;
	}
	if (per < 1)
		per = 1;
	k1 = floordiv(b, per);
	rows = (p.h - 1) * f->sy / (f->sy > 2 ? 2 : 1);
	if (k1 - floordiv(a, per) + 1 < rows)
		rows = (int)(k1 - floordiv(a, per) + 1);
	p.ax.time = p.ax.log = 0;
	p.ax.lo = 0;
	p.ax.hi = v->p;
	p.ay.lo = 0;
	p.ay.hi = rows * v->p;
	plaxes(&p, "s", 0, CDIM);
	clipto(&p);
	for (i = 0; i < v->n; i++) {
		s = vat(v, i);
		if (s->kind != SDATA || s->t > b || s->t <= a)
			continue;
		k = floordiv(s->t, per);
		if (k1 - k >= rows)
			continue;
		fbset(f, (int)plx(&p, (s->t - k * per) / US), p.y * f->sy + (int)((double)(k1 - k) / rows * p.h * f->sy), fcol(v, 0));
		n++;
	}
	unclip(&p);
	fbtext(f, p.x, p.y, CDIM, 0, "%d events, %d rows of %g s, newest on top", n, rows, v->p);
}

static void
scalebar(struct view *v, int row, double lo, double hi, const char *u)
{
	struct fb *f = &v->fb;
	int i, k;

	k = fbtext(f, 0, row, CDIM, 0, "%.4g ", lo);
	for (i = 0; i < 16 && k < f->cols; i++, k++)
		vheat(v, k, row, 1, 1, i / 15.0);
	fbtext(f, k, row, CDIM, 0, " %.4g %s; blank: no data", hi, u ? u : "");
}

static void
dheat(struct view *v)
{
	struct fb *f = &v->fb;
	struct plot p;
	struct ser r;
	int64_t a, b, per = llround(v->p * US), k, k0;
	int g[256], ng, nb = v->nb ? v->nb : 16, i, j, x, y, nx;
	double *h, lo = INFINITY, hi = -INFINITY, top = 0, e;
	struct samp *s;

	if (!range(v, &a, &b)) {
		nodata(v);
		return;
	}
	body(v, &p);
	p.h--;
	p.ax.time = 1;
	p.ax.lo = a / US;
	p.ax.hi = b / US;
	if (v->hasg) {
		ng = groups(v, g, 256, a, b);
		p.h--;
		ng = ng > p.h ? p.h : ng;
		if (ng < 1) {
			nodata(v);
			return;
		}
		p.x += 12;
		p.w -= 12;
		{
			struct ser *q = xalloc(ng * sizeof *q);
			for (i = 0; i < ng; i++) {
				mkser(v, &q[i], 0, g[i], v->p, a, b);
				for (j = 0; j < q[i].n; j++)
					if (q[i].b[j].n) {
						lo = q[i].b[j].v < lo ? q[i].b[j].v : lo;
						hi = q[i].b[j].v > hi ? q[i].b[j].v : hi;
					}
			}
			if (v->fy) {
				lo = v->ay.lo;
				hi = v->ay.hi;
			}
			for (i = 0; i < ng; i++) {
				y = p.y + i * p.h / ng;
				fbtext(f, 0, y, CTXT, 0, "%.11s", v->cat[g[i]]);
				for (x = 0; x < p.w; x++) {
					k = floordiv(a + (int64_t)((x + 0.5) / p.w * (b - a)), per) - q[i].k0;
					if (k >= 0 && k < q[i].n && q[i].b[k].n)
						vheat(v, p.x + x, y, 1, (i + 1) * p.h / ng - i * p.h / ng, hi > lo ? (q[i].b[k].v - lo) / (hi - lo) : 0.5);
				}
				free(q[i].b);
			}
			free(q);
		}
		scalebar(v, f->rows - 1, lo, hi, v->lab[1]);
		return;
	}
	if (v->scale > 0) {
		mkser(v, &r, 0, -1, v->p / nb < 1 ? 1 : v->p / nb, a, b);
	} else {
		memset(&r, 0, sizeof r);
		r.b = xalloc((v->n + 1) * sizeof *r.b);
		for (i = 0; i < v->n; i++) {
			s = vat(v, i);
			if (s->kind == SDATA && isfinite(s->v[0]) && s->t > a && s->t <= b) {
				r.b[r.n].v = s->v[0];
				r.b[r.n].s = s->t;
				r.b[r.n++].n = 1;
			}
		}
	}
	for (i = 0; i < r.n; i++)
		if (r.b[i].n) {
			lo = r.b[i].v < lo ? r.b[i].v : lo;
			hi = r.b[i].v > hi ? r.b[i].v : hi;
		}
	if (v->fy) {
		p.ay = v->ay;
	} else
		axfit(&p.ay, lo, hi);
	k0 = floordiv(a, per);
	nx = (int)(floordiv(b, per) - k0 + 1 > 4096 ? 4096 : floordiv(b, per) - k0 + 1);
	h = xalloc((size_t)nx * nb * sizeof *h);
	for (i = 0; i < r.n; i++) {
		if (!r.b[i].n)
			continue;
		k = v->scale > 0 ? floordiv(llround((r.k0 + i) * (v->p / nb < 1 ? 1 : v->p / nb) * US), per) - k0 : floordiv((int64_t)r.b[i].s, per) - k0;
		e = axpos(&p.ay, r.b[i].v) * nb;
		y = e == nb ? nb - 1 : (int)floor(e);
		if (k >= 0 && k < nx && y >= 0 && y < nb && ++h[k * nb + y] > top)
			top = h[k * nb + y];
	}
	plaxes(&p, "UTC", ylab(v), CDIM);
	clipto(&p);
	for (x = 0; x < p.w; x++)
		for (y = 0; y < p.h; y++) {
			k = floordiv(a + (int64_t)((x + 0.5) / p.w * (b - a)), per) - k0;
			j = nb - 1 - (int)((y + 0.5) * nb / p.h);
			if (k >= 0 && k < nx && h[k * nb + j] > 0)
				vheat(v, p.x + x, p.y + y, 1, 1, h[k * nb + j] / top);
		}
	marks(v, &p, 0);
	unclip(&p);
	scalebar(v, f->rows - 1, 0, top, "values per cell");
	free(h);
	free(r.b);
}

static void
dcal(struct view *v)
{
	struct fb *f = &v->fb;
	struct ser r;
	int64_t a, b, d0, d1, k;
	int nc = (int)(86400 / v->p + 0.5), rows = f->rows - 3, x, y, w, x0 = 11, c;
	double lo = INFINITY, hi = -INFINITY;
	struct tm tm;
	time_t t;
	char l[16];

	if (v->p <= 0 || fabs(nc * v->p - 86400) > 1e-6) {
		vsay(v, "The period must divide a day: -p 3600, 1800, 900, ...");
		return;
	}
	if (!range(v, &a, &b)) {
		nodata(v);
		return;
	}
	mkser(v, &r, 0, -1, v->p, a, b);
	for (x = 0; x < r.n; x++)
		if (r.b[x].n) {
			lo = r.b[x].v < lo ? r.b[x].v : lo;
			hi = r.b[x].v > hi ? r.b[x].v : hi;
		}
	if (v->fy) {
		lo = v->ay.lo;
		hi = v->ay.hi;
	}
	d1 = floordiv(b, 86400000000LL);
	d0 = floordiv(a + 1, 86400000000LL);
	if (d1 - d0 + 1 > rows)
		d0 = d1 - rows + 1;
	w = f->cols - x0;
	for (c = 0; c < 24; c += w >= 72 ? 2 : 6)
		fbtext(f, x0 + c * w / 24, 1, CDIM, 0, "%02d", c);
	for (y = 0; y <= d1 - d0 && y < rows; y++) {
		t = (time_t)((d0 + y) * 86400);
		gmtime_r(&t, &tm);
		strftime(l, sizeof l, "%Y-%m-%d", &tm);
		fbtext(f, 0, y + 2, CTXT, 0, "%s", l);
		for (x = 0; x < w; x++) {
			k = (d0 + y) * nc + (int64_t)((x + 0.5) * nc / w) - r.k0;
			if (k >= 0 && k < r.n && r.b[k].n)
				vheat(v, x0 + x, y + 2, 1, 1, hi > lo ? (r.b[k].v - lo) / (hi - lo) : 0.5);
		}
	}
	scalebar(v, f->rows - 1, lo, hi, ylab(v));
	free(r.b);
}

static void
dpolar(struct view *v)
{
	struct fb *f = &v->fb;
	int64_t a, b;
	int n = v->nb ? v->nb : 24, i, k, m = 0;
	struct bin *q;
	double hi = 0, R, cx, cy, ry, an, x, y, px = NAN, py = NAN, fxx = NAN, fyy = NAN, r;
	struct samp *s;

	if (!range(v, &a, &b)) {
		nodata(v);
		return;
	}
	q = xalloc(n * sizeof *q);
	for (i = 0; i < v->n; i++) {
		s = vat(v, i);
		if (s->kind != SDATA || s->t <= a || s->t > b || isnan(s->v[0]) || (v->scale > 0 && !(s->v[1] > 0)))
			continue;
		an = s->t / US / v->per;
		k = (int)((an - floor(an)) * n);
		k = k >= n ? n - 1 : k;
		q[k].s += s->v[0];
		q[k].d += s->v[1];
		q[k].n++;
	}
	for (i = 0; i < n; i++)
		if (q[i].n) {
			q[i].v = v->scale > 0 ? v->scale * q[i].s / q[i].d : q[i].s / q[i].n;
			q[i].lo = v->scale > 0 ? v->scale * plo(q[i].s, v->conf) / q[i].d : q[i].v;
			q[i].hi = v->scale > 0 ? v->scale * phi(q[i].s, v->conf) / q[i].d : q[i].v;
			hi = q[i].hi > hi ? q[i].hi : hi;
			m++;
		}
	if (v->fy)
		hi = v->ay.hi;
	cx = f->w / 2.0;
	cy = (f->rows + 1) / 2.0 * f->sy;
	R = f->w / 2.0 - f->sx * 4;
	ry = f->sy / (f->sx * f->asp);
	if (R * ry > (f->rows - 3) / 2.0 * f->sy)
		R = (f->rows - 3) / 2.0 * f->sy / ry;
	if (R < 2 || !(hi > 0)) {
		vsay(v, R < 2 ? "Too small." : "No positive values.");
		free(q);
		return;
	}
	fbcirc(f, cx, cy, R, cdim(CDIM, 0.6), 0);
	fbcirc(f, cx, cy, R / 2, cdim(CDIM, 0.6), 0);
	for (i = 0; i < n; i++) {
		an = 6.283185307 * (i + 0.5) / n;
		if (!q[i].n) {
			px = NAN;
			continue;
		}
		fbline(f, cx + sin(an) * R * q[i].lo / hi, cy - cos(an) * R * ry * q[i].lo / hi, cx + sin(an) * R * q[i].hi / hi, cy - cos(an) * R * ry * q[i].hi / hi, cdim(fcol(v, 0), 0.5));
		r = q[i].v / hi * R;
		x = cx + sin(an) * r;
		y = cy - cos(an) * r * ry;
		if (!isnan(px))
			fbline(f, px, py, x, y, fcol(v, 0));
		else
			fbset(f, (int)x, (int)y, fcol(v, 0));
		if (i == 0) {
			fxx = x;
			fyy = y;
		}
		px = x;
		py = y;
	}
	if (!isnan(px) && !isnan(fxx))
		fbline(f, px, py, fxx, fyy, fcol(v, 0));
	for (i = 0; i < 4; i++) {
		char l[32];
		double h = v->per * i / 4;
		int c, rr;
		if (v->per == 86400)
			snprintf(l, sizeof l, "%02.0fh", h / 3600);
		else
			snprintf(l, sizeof l, "%gs", h);
		c = (int)((cx + sin(i * 1.5707963) * R) / f->sx) + (i == 1 ? 1 : i == 3 ? -(int)strlen(l) - 1 : -(int)strlen(l) / 2);
		rr = (int)((cy - cos(i * 1.5707963) * R * ry) / f->sy) + (i == 0 ? -1 : i == 2);
		fbtext(f, c, rr, CDIM, 0, "%s", l);
	}
	fbtext(f, 0, f->rows - 1, CDIM, 0, "rim %.4g %s, %d of %d phases seen", hi, ylab(v), m, n);
	free(q);
}

static void
dpar(struct view *v)
{
	struct fb *f = &v->fb;
	int64_t a, b;
	double lo[NV], hi[NV], x, y, px, py, e, cl = INFINITY, ch = -INFINITY;
	int i, j, n = v->nf, cat[NV] = {0}, top = 2 * f->sy, bot = (f->rows - 1) * f->sy - 1;
	struct samp *s;
	char nm[512], *q;

	if (n < 2) {
		vsay(v, "This view needs two to eight fields: -f a,b,c");
		return;
	}
	if (!range(v, &a, &b)) {
		nodata(v);
		return;
	}
	for (j = 0; j < n; j++) {
		lo[j] = INFINITY;
		hi[j] = -INFINITY;
	}
	for (i = 0; i < v->n; i++) {
		s = vat(v, i);
		if (s->kind != SDATA || s->t <= a || s->t > b)
			continue;
		for (j = 0; j < n; j++) {
			e = s->v[j];
			if (isnan(e) && s->s[j] >= 0) {
				e = s->s[j];
				cat[j] = 1;
			}
			if (!isfinite(e))
				continue;
			lo[j] = e < lo[j] ? e : lo[j];
			hi[j] = e > hi[j] ? e : hi[j];
		}
		if (isfinite(s->c)) {
			cl = s->c < cl ? s->c : cl;
			ch = s->c > ch ? s->c : ch;
		}
	}
	for (i = 0; i < v->n; i++) {
		uint32_t c;
		s = vat(v, i);
		if (s->kind != SDATA || s->t <= a || s->t > b)
			continue;
		c = v->vc ? cmap(v->cm, ch > cl ? (s->c - cl) / (ch - cl) : 0.5) : s->g >= 0 ? chash(v->cat[s->g]) : fcol(v, 0);
		px = NAN;
		py = 0;
		for (j = 0; j < n; j++) {
			e = s->v[j];
			if (isnan(e) && s->s[j] >= 0)
				e = s->s[j];
			if (!isfinite(e)) {
				px = NAN;
				continue;
			}
			x = f->sx + j * (f->w - 2.0 * f->sx - 1) / (n - 1);
			y = bot - (hi[j] > lo[j] ? (e - lo[j]) / (hi[j] - lo[j]) : 0.5) * (bot - top);
			if (!isnan(px))
				fbline(f, px, py, x, y, c);
			px = x;
			py = y;
		}
	}
	scpy(nm, v->f ? v->f : "", sizeof nm);
	for (j = 0, q = nm; j < n; j++) {
		char *z = q;
		int d = 0, c, l;
		char t[64];
		while (*z && (d || *z != ',')) {
			d += (*z == '(') - (*z == ')');
			z++;
		}
		if (*z)
			*z++ = 0;
		x = 1 + j * (f->cols - 3.0) / (n - 1);
		for (i = 2; i < f->rows - 1; i++)
			fbputc(f, (int)x, i, 0x2502, CDIM, 0);
		l = (int)strlen(q);
		c = j == 0 ? 0 : j == n - 1 ? f->cols - l : (int)x - l / 2;
		fbtext(f, c, 1, CTXT, 0, "%s", q);
		if (cat[j])
			snprintf(t, sizeof t, "names");
		else if (hi[j] < lo[j])
			snprintf(t, sizeof t, "no data");
		else
			snprintf(t, sizeof t, "%.4g..%.4g", lo[j], hi[j]);
		l = (int)strlen(t);
		c = j == 0 ? 0 : j == n - 1 ? f->cols - l : (int)x - l / 2;
		fbtext(f, c, f->rows - 1, CDIM, 0, "%s", t);
		q = z;
	}
}

static void
tmap(struct view *v, struct tot *t, int n, double sum, double x, double y, double w, double h, double cl, double ch)
{
	struct fb *f = &v->fb;
	double row, best, wr, side, a, asp, u, len;
	int i, k;

	while (n > 0 && w >= 1 && h >= 1 && sum > 0) {
		side = h * f->asp < w ? h * f->asp : w;
		a = w * h * f->asp / sum;
		row = 0;
		best = INFINITY;
		for (k = 0; k < n; k++) {
			row += t[k].s;
			len = row * a / side;
			wr = 0;
			u = t[0].s * a / len;
			wr = u > len ? u / len : len / u;
			u = t[k].s * a / len;
			asp = u > len ? u / len : len / u;
			wr = asp > wr ? asp : wr;
			if (wr > best) {
				row -= t[k].s;
				break;
			}
			best = wr;
		}
		if (k == 0)
			k = 1;
		len = row * a / side;
		u = 0;
		for (i = 0; i < k; i++) {
			double s = t[i].s / row, x0, y0, x1, y1;
			uint32_t c;
			int c0, r0, c1, r1, r, q;
			if (h * f->asp < w) {
				x0 = x;
				x1 = x + len;
				y0 = y + u * h;
				y1 = y + (u + s) * h;
			} else {
				y0 = y;
				y1 = y + len / f->asp;
				x0 = x + u * w;
				x1 = x + (u + s) * w;
			}
			u += s;
			c0 = (int)(x0 + 0.5);
			c1 = (int)(x1 + 0.5);
			r0 = (int)(y0 + 0.5);
			r1 = (int)(y1 + 0.5);
			c = v->vc && ch > cl ? cmap(v->cm, (t[i].c - cl) / (ch - cl)) : cdim(chash(v->cat[t[i].g]), 0.6);
			for (r = r0; r < r1; r++)
				for (q = c0; q < c1; q++) {
					int eg = q == c1 - 1, eb = r == r1 - 1;
					if (v->depth == DMONO || f->mode == MASCII)
						fbputc(f, q, r, eg && eb ? 0x253c : eg ? 0x2502 : eb ? 0x2500 : ' ', CDIM, 0);
					else
						fbputc(f, q, r, eg && c1 - c0 > 1 ? 0x2595 : ' ', RGB(0, 0, 0), c);
				}
			if (r1 > r0 && c1 - c0 > 2) {
				uint32_t fg = (c >> 16 & 255) * 3 + (c >> 8 & 255) * 6 + (c & 255) > 1300 ? RGB(0, 0, 0) : RGB(255, 255, 255);
				int mono = v->depth == DMONO || f->mode == MASCII;
				fbtext(f, c0, r0, fg, mono ? 0 : c, "%.*s", c1 - c0 - 1, v->cat[t[i].g]);
				if (r1 - r0 > 2) {
					char z[32];
					snprintf(z, sizeof z, "%.4g", t[i].s);
					fbtext(f, c0, r0 + 1, fg, mono ? 0 : c, "%.*s", c1 - c0 - 1, z);
				}
			}
		}
		if (h * f->asp < w) {
			x += len;
			w -= len;
		} else {
			y += len / f->asp;
			h -= len / f->asp;
		}
		sum -= row;
		t += k;
		n -= k;
	}
}

static void
dtree(struct view *v)
{
	struct tot *t;
	int n, i;
	double sum, cl = INFINITY, ch = -INFINITY;

	if (!v->hasg) {
		vsay(v, "This view needs a group for the labels: -g expr");
		return;
	}
	t = totals(v, &n, &sum, !vopt(v, "sum"));
	while (n && !(t[n - 1].s > 0))
		n--;
	for (i = 0; i < n; i++)
		if (isfinite(t[i].c)) {
			cl = t[i].c < cl ? t[i].c : cl;
			ch = t[i].c > ch ? t[i].c : ch;
		}
	if (!n)
		vsay(v, v->n ? "No positive values: areas cannot represent them." : none);
	else
		tmap(v, t, n, sum, 0, 1, v->fb.cols, v->fb.rows - 1, cl, ch);
	free(t);
}

static void
fft(double *re, double *im, int n)
{
	int i, j, k, m;
	double t, u, wr, wi, a, b;

	for (i = 1, j = 0; i < n; i++) {
		for (k = n >> 1; j & k; k >>= 1)
			j ^= k;
		j ^= k;
		if (i < j) {
			t = re[i]; re[i] = re[j]; re[j] = t;
			t = im[i]; im[i] = im[j]; im[j] = t;
		}
	}
	for (m = 2; m <= n; m <<= 1)
		for (i = 0; i < m / 2; i++) {
			wr = cos(-6.283185307179586 * i / m);
			wi = sin(-6.283185307179586 * i / m);
			for (j = i; j < n; j += m) {
				k = j + m / 2;
				a = re[k] * wr - im[k] * wi;
				b = re[k] * wi + im[k] * wr;
				u = re[j];
				t = im[j];
				re[j] = u + a;
				im[j] = t + b;
				re[k] = u - a;
				im[k] = t - b;
			}
		}
}

static int
segpow(struct view *v, const struct ser *r, int at, int n, double var, double *out)
{
	double re[4096], im[4096], m = 0, w, sw = 0;
	int i;

	for (i = 0; i < n; i++) {
		re[i] = bval(v, &r->b[at + i], v->p);
		if (isnan(re[i]))
			return i + 1;
		m += re[i];
	}
	m /= n;
	for (i = 0; i < n; i++) {
		w = 0.5 - 0.5 * cos(6.283185307179586 * (i + 0.5) / n);
		sw += w * w;
		re[i] = (re[i] - m) * w;
		im[i] = 0;
	}
	fft(re, im, n);
	if (v->scale > 0)
		var = m;
	for (i = 1; i <= n / 2; i++)
		out[i - 1] = var > 0 ? (re[i] * re[i] + im[i] * im[i]) / (sw * var) : 0;
	return 0;
}

static double
servar(struct view *v, const struct ser *r, double *mean, int *cnt)
{
	double m = 0, s = 0, x;
	int i, n = 0;

	for (i = 0; i < r->n; i++) {
		x = bval(v, &r->b[i], v->p);
		if (isnan(x))
			continue;
		n++;
		s += (x - m) * (x - m) * (n - 1) / n;
		m += (x - m) / n;
	}
	*mean = m;
	*cnt = n;
	return n > 1 ? s / (n - 1) : 0;
}

static void
dspec(struct view *v)
{
	struct fb *f = &v->fb;
	struct plot p;
	struct ser r;
	int64_t a, b;
	int n = v->nb ? v->nb : 128, i, j, k, ns = 0, fall = v->vt->name[0] == 'w', cnt, *at;
	double *P, *avg, var, m, hi = 0, lo = INFINITY, th, x, y, px = 0, py = 0;

	if (n < 8 || n > 4096 || (n & (n - 1))) {
		vsay(v, "-n must be a power of two from 8 to 4096");
		return;
	}
	if (!range(v, &a, &b)) {
		nodata(v);
		return;
	}
	mkser(v, &r, 0, -1, v->p, a, b);
	var = servar(v, &r, &m, &cnt);
	P = xalloc((r.n / n + 1) * (size_t)(n / 2) * sizeof *P);
	at = xalloc((r.n / n + 1) * sizeof *at);
	avg = xalloc(n / 2 * sizeof *avg);
	for (i = 0; i + n <= r.n; ) {
		k = segpow(v, &r, i, n, var, P + ns * (n / 2));
		if (k) {
			i += k;
			continue;
		}
		at[ns++] = i;
		i += n;
	}
	if (!ns) {
		char t[200];
		snprintf(t, sizeof t, "A spectrum needs %d consecutive bins of %g s without a gap, %g s in all. There is none yet.", n, v->p, n * v->p);
		vsay(v, t);
		goto out;
	}
	body(v, &p);
	for (i = 0; i < ns; i++)
		for (j = 0; j < n / 2; j++) {
			avg[j] += P[i * (n / 2) + j] / ns;
		}
	if (!v->fx) {
		p.ax.lo = p.ax.log ? 1 / (n * v->p) : 0;
		p.ax.hi = 0.5 / v->p;
	}
	if (fall) {
		p.ay.lo = 0;
		p.ay.hi = 1;
		p.h--;
		fbtext(f, 0, f->rows - 1, CDIM, 0, "%d segments of %g s, newest on top; 0 to %.4g Hz; colour log power 0.1 to 100 x %s", ns, n * v->p, p.ax.hi, v->scale > 0 ? "counting noise" : "variance");
		for (k = 0; k < p.h && k < ns; k++) {
			time_t t = (time_t)((r.k0 + at[ns - 1 - k]) * v->p);
			struct tm tm;
			char l[16];
			gmtime_r(&t, &tm);
			strftime(l, sizeof l, "%H:%M:%S", &tm);
			fbtext(f, 0, p.y + k, CDIM, 0, "%s", l);
			for (i = 0; i < p.w - 9; i++) {
				j = (int)((i + 0.5) * (n / 2) / (p.w - 9));
				x = P[(ns - 1 - k) * (n / 2) + j];
				vheat(v, 9 + i, p.y + k, 1, 1, x > 0 ? (log10(x) + 1) / 3 : 0);
			}
		}
		goto out;
	}
	th = gaminv(1 - 0.01 / (n / 2), ns) / ns;
	for (j = 0; j < n / 2; j++) {
		hi = avg[j] > hi ? avg[j] : hi;
		lo = avg[j] > 0 && avg[j] < lo ? avg[j] : lo;
	}
	hi = hi > th ? hi : th;
	if (!v->fy)
		axfit(&p.ay, p.ay.log ? lo : 0, hi * 1.1);
	plaxes(&p, "Hz", v->lab[1] ? v->lab[1] : v->scale > 0 ? "power/noise" : "power/var", CDIM);
	clipto(&p);
	for (x = p.x * f->sx; x < (p.x + p.w) * f->sx; x += 1) {
		if ((int)x % 4 < 2)
			fbset(f, (int)x, (int)ply(&p, 1), RGB(0, 190, 135));
		fbset(f, (int)x, (int)ply(&p, th), RGB(220, 110, 60));
	}
	for (j = 0; j < n / 2; j++) {
		x = plx(&p, (j + 1) / (n * v->p));
		y = ply(&p, avg[j]);
		if (j)
			fbline(f, px, py, x, y, fcol(v, 0));
		px = x;
		py = y;
	}
	unclip(&p);
	fbtext(f, p.x + 13, p.y, CDIM, 0, "%d segments of %d x %g s; line: 1%% level %.3g", ns, n, v->p, th);
out:
	free(P);
	free(at);
	free(avg);
	free(r.b);
}

static void
drecur(struct view *v)
{
	struct fb *f = &v->fb;
	struct ser r;
	int64_t a, b;
	int n, i, j, cnt, hits = 0, pairs = 0, W, H;
	double var, m, e, x, y, sx, sy;

	if (!range(v, &a, &b)) {
		nodata(v);
		return;
	}
	mkser(v, &r, 0, -1, v->p, a, b);
	var = servar(v, &r, &m, &cnt);
	e = v->eps >= 0 ? v->eps : 0.5 * sqrt(var);
	n = r.n > 512 ? 512 : r.n;
	if (cnt < 2) {
		vsay(v, "Fewer than two complete bins.");
		free(r.b);
		return;
	}
	H = (f->rows - 2) * f->sy;
	W = (int)(H * f->sx * f->asp / f->sy);
	W = W > f->w ? f->w : W;
	sx = (double)W / n;
	sy = (double)H / n;
	for (i = 0; i < n; i++)
		for (j = 0; j < n; j++) {
			x = bval(v, &r.b[r.n - n + i], v->p);
			y = bval(v, &r.b[r.n - n + j], v->p);
			if (isnan(x) || isnan(y))
				continue;
			if (i != j)
				pairs++;
			if (fabs(x - y) > e)
				continue;
			if (i != j)
				hits++;
			fbfill(f, i * sx, f->sy + H - 1 - (j + 1) * sy + 1, (i + 1) * sx - 1, f->sy + H - 1 - j * sy, i == j ? CDIM : fcol(v, 0));
		}
	fbtext(f, 0, f->rows - 1, CDIM, 0, "%d bins of %g s, |difference| <= %.4g, rate %.3f, gaps stay blank", n, v->p, e, pairs ? (double)hits / pairs : 0);
	free(r.b);
}

static void
dcorr(struct view *v)
{
	struct fb *f = &v->fb;
	struct plot p;
	struct ser r;
	int64_t a, b;
	int L = v->nb ? v->nb : 40, i, k, cnt, n;
	double var, m, *c, *e, top = 0, x, y;

	if (!range(v, &a, &b)) {
		nodata(v);
		return;
	}
	mkser(v, &r, 0, -1, v->p, a, b);
	var = servar(v, &r, &m, &cnt);
	if (cnt < 10 || !(var > 0)) {
		vsay(v, "Autocorrelation needs at least ten bins that are not all equal.");
		free(r.b);
		return;
	}
	c = xalloc((L + 1) * sizeof *c);
	e = xalloc((L + 1) * sizeof *e);
	for (k = 1; k <= L; k++) {
		for (i = n = 0; i + k < r.n; i++) {
			x = bval(v, &r.b[i], v->p);
			y = bval(v, &r.b[i + k], v->p);
			if (isnan(x) || isnan(y))
				continue;
			c[k] += (x - m) * (y - m);
			n++;
		}
		c[k] = n > 2 ? c[k] / n / var : NAN;
		e[k] = n > 2 ? 1.96 / sqrt(n) : NAN;
		if (fabs(c[k]) > top)
			top = fabs(c[k]);
		if (e[k] > top)
			top = e[k];
	}
	body(v, &p);
	if (!v->fy) {
		p.ay.log = 0;
		p.ay.lo = -(top * 1.2);
		p.ay.hi = top * 1.2;
	}
	p.ax.log = p.ax.time = 0;
	p.ax.lo = 0;
	p.ax.hi = L + 1;
	plaxes(&p, "lag, bins", "r", CDIM);
	clipto(&p);
	fbline(f, p.x * f->sx, ply(&p, 0), (p.x + p.w) * f->sx, ply(&p, 0), CDIM);
	for (k = 1; k <= L; k++) {
		fbfill(f, plx(&p, k - 0.3), ply(&p, 0), plx(&p, k + 0.3), ply(&p, c[k]), fabs(c[k]) > e[k] ? RGB(240, 160, 40) : fcol(v, 0));
		fbline(f, plx(&p, k - 0.5), ply(&p, e[k]), plx(&p, k + 0.5), ply(&p, e[k]), RGB(0, 190, 135));
		fbline(f, plx(&p, k - 0.5), ply(&p, -e[k]), plx(&p, k + 0.5), ply(&p, -e[k]), RGB(0, 190, 135));
	}
	unclip(&p);
	fbtext(f, p.x + 2, p.y, CDIM, 0, "%d bins of %g s; lines: 95%% for one lag if uncorrelated", cnt, v->p);
	free(c);
	free(e);
	free(r.b);
}

static void
ddisp(struct view *v)
{
	struct fb *f = &v->fb;
	struct plot p;
	struct ser r;
	int64_t a, b;
	int i, j, k, w, n, np = 0;
	double x, s, m, q, L[20], D[20], lo[20], hi[20], top = 0, bot = INFINITY;

	if (!(v->scale > 0)) {
		vsay(v, "The index of dispersion is defined for counts with durations: use -r and two fields.");
		return;
	}
	if (!range(v, &a, &b)) {
		nodata(v);
		return;
	}
	mkser(v, &r, 0, -1, v->p, a, b);
	for (k = 0, w = 1; k < 20 && r.n / w >= 8; k++, w *= 2) {
		n = 0;
		m = q = 0;
		for (i = 0; i + w <= r.n; i += w) {
			for (s = 0, j = 0; j < w; j++) {
				x = bval(v, &r.b[i + j], v->p);
				if (isnan(x) || r.b[i + j].d < 0.95 * v->p * US || r.b[i + j].d > 1.05 * v->p * US)
					break;
				s += r.b[i + j].s;
			}
			if (j < w)
				continue;
			n++;
			q += (s - m) * (s - m) * (n - 1) / n;
			m += (s - m) / n;
		}
		if (n < 8 || !(m > 0))
			continue;
		L[np] = w * v->p;
		D[np] = q / (n - 1) / m;
		lo[np] = chi2q(0.005, n - 1) / (n - 1);
		hi[np] = chi2q(0.995, n - 1) / (n - 1);
		top = hi[np] > top ? hi[np] : top;
		top = D[np] > top ? D[np] : top;
		bot = lo[np] < bot ? lo[np] : bot;
		bot = D[np] < bot ? D[np] : bot;
		np++;
	}
	free(r.b);
	if (np < 2) {
		vsay(v, "Fewer than eight complete windows at two interval lengths.");
		return;
	}
	body(v, &p);
	if (!v->fy)
		axfit(&p.ay, p.ay.log ? bot : 0, top * 1.1);
	p.ax.log = 1;
	p.ax.lo = L[0] / 1.3;
	p.ax.hi = L[np - 1] * 1.3;
	plaxes(&p, "", "variance/mean", CDIM);
	for (i = 0; i < np; i++) {
		char t[24];
		snprintf(t, sizeof t, "%gs", L[i]);
		j = (int)(plx(&p, L[i]) / f->sx) - (int)strlen(t) / 2;
		if (!(i & 1) || p.w / np > 7)
			fbtext(f, j, p.y + p.h, CDIM, 0, "%s", t);
	}
	clipto(&p);
	for (x = p.x * f->sx; x < (p.x + p.w) * f->sx; x += 1)
		if ((int)x % 4 < 2)
			fbset(f, (int)x, (int)ply(&p, 1), RGB(0, 190, 135));
	for (i = 0; i < np; i++) {
		fbline(f, plx(&p, L[i]), ply(&p, lo[i]), plx(&p, L[i]), ply(&p, hi[i]), CDIM);
		fbline(f, plx(&p, L[i]) - 2, ply(&p, lo[i]), plx(&p, L[i]) + 2, ply(&p, lo[i]), CDIM);
		fbline(f, plx(&p, L[i]) - 2, ply(&p, hi[i]), plx(&p, L[i]) + 2, ply(&p, hi[i]), CDIM);
		fbputc(f, (int)(plx(&p, L[i]) / f->sx), (int)(ply(&p, D[i]) / f->sy), f->mode == MASCII ? 'o' : 0x25cf, D[i] > hi[i] || D[i] < lo[i] ? RGB(240, 160, 40) : fcol(v, 0), 0);
	}
	unclip(&p);
	fbtext(f, p.x + 15, p.y, CDIM, 0, "bars: central 99%% for a constant Poisson rate");
}

static void
addline(struct view *v, int64_t t, const char *s)
{
	int i;

	if (!v->ln) {
		v->ln = xalloc(LNS * sizeof *v->ln);
		v->lt = xalloc(LNS * sizeof *v->lt);
	}
	if (v->nl == LNS) {
		free(v->ln[v->lh]);
		v->ln[v->lh] = 0;
		v->lh = (v->lh + 1) % LNS;
		v->nl--;
		v->drop++;
	}
	i = (v->lh + v->nl++) % LNS;
	v->ln[i] = strdup(s);
	if (!v->ln[i])
		die(EFAIL, "out of memory");
	v->lt[i] = t;
}

static void
fraw(struct view *v, const struct rec *r)
{
	char b[LMAX];

	memcpy(b, r->line, r->len);
	b[r->len] = 0;
	b[strcspn(b, "\n")] = 0;
	addline(v, r->t, b);
}

static void
flog(struct view *v, const struct rec *r)
{
	static const char *ev[] = {"alert", "gap", "reset", "dup", "note", "diag", "session", "late", "lost", "bad", "disk", "recover", "pdrop", "det", 0};
	char b[LMAX * 2], u[32];
	const struct key *k;
	const char *q;
	time_t t;
	struct tm tm;
	int i, n;

	for (i = 0; ev[i] && strcmp(ev[i], r->f[2]); i++)
		;
	if (!ev[i] && !v->key && !v->vflt)
		return;
	t = (time_t)floordiv(r->t, 1000);
	gmtime_r(&t, &tm);
	strftime(u, sizeof u, "%m-%d %H:%M:%S", &tm);
	if (riskey(r, "alert") && r->nf > 5) {
		snprintf(b, sizeof b, "%s  %s %s: %s", u, r->f[4], r->f[3], r->f[5]);
		addline(v, r->t, b);
		return;
	}
	n = snprintf(b, sizeof b, "%s  %-6s %-7s", u, r->f[1], r->f[2]);
	for (k = schema; k->name && strcmp(k->name, r->f[2]); k++)
		;
	q = k->name ? k->vals : "";
	for (i = 3; i < r->nf && n < LMAX; i++) {
		int l = (int)strcspn(q, " ");
		char z[32];
		const char *val = r->f[i];
		if (l == 2 && q[0] == 't' && (q[1] == '0' || q[1] == '1') && isfinite(fnum(val)) && fabs(fnum(val)) < 1e12) {
			t = (time_t)floor(fnum(val));
			gmtime_r(&t, &tm);
			strftime(z, sizeof z, "%H:%M:%S", &tm);
			val = z;
		}
		if (l == 4 && !strncmp(q, "text", 4))
			l = 0;
		n += snprintf(b + n, sizeof b - n, " %.*s%s%s", l, q, l ? "=" : "", val);
		q += strcspn(q, " ");
		q += *q == ' ';
	}
	addline(v, r->t, b);
}

static void
dlines(struct view *v)
{
	struct fb *f = &v->fb;
	int rows = f->rows - 1, end = v->nl, i, c, raw = v->vt->name[0] == 'r', k;
	const char *s, *key;
	uint32_t col;
	char kb[64];

	if (!v->nl) {
		vsay(v, raw ? none : "No events.");
		return;
	}
	if (v->cur != NOTIME)
		while (end > 1 && v->lt[(v->lh + end - 1) % LNS] > v->cur)
			end--;
	end -= v->scroll;
	if (end < rows)
		end = rows < v->nl ? rows : v->nl;
	for (i = 0; i < rows && end - rows + i < v->nl; i++) {
		k = end - rows + i;
		if (end < rows)
			k = i;
		if (k < 0 || k >= end)
			continue;
		k = (v->lh + k) % LNS;
		s = v->ln[k];
		col = CTXT;
		if (raw) {
			key = strchr(s, '\t');
			key = key ? strchr(key + 1, '\t') : 0;
			scpy(kb, key ? key + 1 : "", sizeof kb);
			kb[strcspn(kb, "\t")] = 0;
			col = chash(kb);
		} else if (strstr(s, " alert ") || strstr(s, "st=alarm"))
			col = RGB(240, 140, 60);
		else if (strstr(s, " gap ") || strstr(s, " lost "))
			col = RGB(220, 110, 110);
		if (v->sel0 != NOTIME && v->lt[k] >= v->sel0 && v->lt[k] <= v->sel1)
			fbtext(f, 0, i + 1, CCUR, CSEL, ">");
		for (c = 1; *s && c < f->cols; ) {
			uint32_t cp = u8get(&s);
			if (cp == '\t') {
				c += raw ? 2 : 1;
				continue;
			}
			fbputc(f, c++, i + 1, cp, col, 0);
		}
		if (*s)
			fbputc(f, f->cols - 1, i + 1, '>', CDIM, 0);
	}
}

struct trow {
	char id[64];
	char val[12][48];
	int64_t t;
	long n;
	int nv;
};

struct tab {
	struct trow r[256];
	int n;
	long lost;
	char names[12][24];
	int nn;
};

static void
ftab(struct view *v, const struct rec *r)
{
	struct tab *t = v->priv;
	struct trow *w;
	char id[64], g[1][64], s[NV][64];
	double x[NV];
	int i;

	if (!t)
		t = v->priv = xalloc(sizeof *t);
	if (v->vg && vmexpr(v->vg, r, x, g, 1) == 1)
		scpy(id, g[0], sizeof id);
	else
		snprintf(id, sizeof id, "%.30s %.30s", r->f[1], r->f[2]);
	for (i = 0; i < t->n && strcmp(t->r[i].id, id); i++)
		;
	if (i == t->n) {
		if (t->n == LEN(t->r)) {
			t->lost++;
			return;
		}
		for (i = t->n++; i > 0 && strcmp(t->r[i - 1].id, id) > 0; i--)
			t->r[i] = t->r[i - 1];
		memset(&t->r[i], 0, sizeof t->r[i]);
		strcpy(t->r[i].id, id);
	}
	w = &t->r[i];
	w->t = r->t;
	w->n++;
	if (v->vf) {
		w->nv = vmexpr(v->vf, r, x, s, NV);
		for (i = 0; i < w->nv; i++)
			scpy(w->val[i], s[i], sizeof w->val[i]);
	} else
		for (w->nv = 0; w->nv < 12 && w->nv + 3 < r->nf; w->nv++)
			scpy(w->val[w->nv], r->f[w->nv + 3], sizeof w->val[0]);
}

static void
rtab(struct view *v)
{
	free(v->priv);
	v->priv = 0;
}

static void
dtab(struct view *v)
{
	struct fb *f = &v->fb;
	struct tab *t = v->priv;
	int w[14] = {0}, i, j, c, l, sc;
	char b[64], hd[512];
	const char *q;

	if (!t) {
		nodata(v);
		return;
	}
	for (i = 0; i < t->n; i++) {
		l = (int)strlen(t->r[i].id);
		w[0] = l > w[0] ? l : w[0];
		for (j = 0; j < t->r[i].nv; j++) {
			l = (int)strlen(t->r[i].val[j]);
			l = l > 20 ? 20 : l;
			w[j + 2] = l > w[j + 2] ? l : w[j + 2];
		}
	}
	w[1] = 8;
	scpy(hd, v->f ? v->f : "", sizeof hd);
	fbtext(f, 0, 1, CDIM, 0, "group");
	c = w[0] < 5 ? 6 : w[0] + 1;
	fbtext(f, c, 1, CDIM, 0, "age s");
	c += 9;
	for (j = 0, q = hd; j < NV && *q && v->f; j++) {
		l = (int)strcspn(q, ",");
		w[j + 2] = l > w[j + 2] ? l : w[j + 2];
		fbtext(f, c, 1, CDIM, 0, "%.*s", l, q);
		c += w[j + 2] + 1;
		q += l;
		q += *q == ',';
	}
	sc = v->scroll > t->n - (f->rows - 2) ? t->n - (f->rows - 2) : v->scroll;
	sc = sc < 0 ? 0 : sc;
	for (i = sc; i < t->n && i - sc < f->rows - 2; i++) {
		fbtext(f, 0, i - sc + 2, chash(t->r[i].id), 0, "%s", t->r[i].id);
		c = w[0] < 5 ? 6 : w[0] + 1;
		snprintf(b, sizeof b, "%.1f", (v->now - t->r[i].t) / 1000.0);
		fbtext(f, c, i - sc + 2, CTXT, 0, "%s", b);
		c += 9;
		for (j = 0; j < t->r[i].nv; j++) {
			fbtext(f, c, i - sc + 2, CTXT, 0, "%.20s", t->r[i].val[j]);
			c += w[j + 2] + 1;
		}
	}
	if (t->lost)
		fbtext(f, 0, f->rows - 1, RGB(220, 110, 110), 0, "%ld records of further groups not shown", t->lost);
}

struct hsrc {
	char name[32], mode[12], gapr[32];
	int64_t last;
	long recs, gaps, resets, dups, lost;
	double down, bat, p50, p99, max;
	long polls, missed, tout;
};

struct hst {
	struct hsrc s[32];
	int n;
	long more;
};

static void
fhealth(struct view *v, const struct rec *r)
{
	struct hst *h = v->priv;
	struct hsrc *s;
	double x;
	const char *m;
	int i;

	if (!h)
		h = v->priv = xalloc(sizeof *h);
	for (i = 0; i < h->n && strncmp(h->s[i].name, r->f[1], sizeof h->s[i].name - 1); i++)
		;
	if (i == h->n) {
		if (h->n == LEN(h->s)) {
			h->more++;
			return;
		}
		s = &h->s[h->n++];
		scpy(s->name, r->f[1], sizeof s->name);
		strcpy(s->mode, "-");
		s->bat = s->p50 = s->p99 = s->max = NAN;
		s->last = NOTIME;
	}
	s = &h->s[i];
	if (riskey(r, "gap")) {
		s->gaps++;
		x = rval(r, "t1") - rval(r, "t0");
		s->down += isfinite(x) ? x : 0;
		scpy(s->gapr, rget(r, "reason") ? rget(r, "reason") : "", sizeof s->gapr);
		return;
	}
	s->recs++;
	if (s->last == NOTIME || r->t > s->last)
		s->last = r->t;
	if (riskey(r, "session") && (m = rget(r, "mode")))
		scpy(s->mode, m, sizeof s->mode);
	else if (riskey(r, "bat"))
		s->bat = rval(r, "volts");
	else if (riskey(r, "reset"))
		s->resets++;
	else if (riskey(r, "dup"))
		s->dups++;
	else if (riskey(r, "lost") || riskey(r, "pdrop"))
		s->lost += (long)(rval(r, "n") > 0 ? rval(r, "n") : 0);
	else if (riskey(r, "poll")) {
		s->p50 = rval(r, "p50_us");
		s->p99 = rval(r, "p99_us");
		s->max = rval(r, "max_us") > s->max || isnan(s->max) ? rval(r, "max_us") : s->max;
		s->polls += (long)(rval(r, "polls") > 0 ? rval(r, "polls") : 0);
		s->missed += (long)(rval(r, "missed") > 0 ? rval(r, "missed") : 0);
		s->tout += (long)(rval(r, "timeouts") > 0 ? rval(r, "timeouts") : 0);
	}
}

static char *
opt(char *b, double x, double k, int dec)
{
	if (isnan(x))
		strcpy(b, "-");
	else
		sprintf(b, "%.*f", dec, x * k > 1e9 ? 1e9 : x * k);
	return b;
}

static void
dhealth(struct view *v)
{
	struct fb *f = &v->fb;
	struct hst *h = v->priv;
	struct hsrc *s;
	int i, r = 2, two = f->cols < 100;
	double age;
	char a[4][32];
	uint32_t c;

	if (!h) {
		vsay(v, none);
		return;
	}
	fbtext(f, 0, 1, CDIM, 0, "%-10s %-5s %8s %8s %5s %8s %6s", "source", "mode", "seen s", "records", "gaps", "down s", "volts");
	if (!two)
		fbtext(f, 57, 1, CDIM, 0, "%7s %7s %7s %6s %6s %5s", "p50 ms", "p99 ms", "max ms", "missed", "tmout", "lost");
	for (i = 0; i < h->n && r < f->rows; i++) {
		s = &h->s[i];
		age = s->last == NOTIME ? NAN : (v->now - s->last) / 1000.0;
		c = !(age < 60) ? RGB(220, 110, 110) : age > 10 ? RGB(230, 190, 80) : RGB(0, 190, 135);
		fbtext(f, 0, r, c, 0, "%-10.10s %-5.5s %8s", s->name, s->mode, opt(a[0], age, 1, 1));
		fbtext(f, 26, r, CTXT, 0, "%8ld %5ld %8.0f %6s", s->recs, s->gaps, s->down, opt(a[0], s->bat, 1, 2));
		if (two)
			r++;
		if (r < f->rows && (!two || !isnan(s->p50) || s->lost || s->gapr[0])) {
			if (two)
				fbtext(f, 2, r, CDIM, 0, "poll ms %s/%s/%s missed %ld timeouts %ld resets %ld dup %ld lost %ld %s", opt(a[0], s->p50, 1e-3, 1), opt(a[1], s->p99, 1e-3, 1), opt(a[2], s->max, 1e-3, 1), s->missed, s->tout, s->resets, s->dups, s->lost, s->gapr);
			else
				fbtext(f, 57, r, CTXT, 0, "%7s %7s %7s %6ld %6ld %5ld %s", opt(a[0], s->p50, 1e-3, 1), opt(a[1], s->p99, 1e-3, 1), opt(a[2], s->max, 1e-3, 1), s->missed, s->tout, s->lost, s->gapr);
			r++;
		} else if (!two)
			r++;
	}
	if (h->more)
		fbtext(f, 0, f->rows - 1, RGB(220, 110, 110), 0, "more than %d sources", LEN(h->s));
}

struct dop {
	char op;
	double a[5];
	uint32_t c;
	char s[64];
};

struct canv {
	struct dop *d[2];
	int n[2];
	double r[2][4];
	long over;
	int shown;
};

static uint32_t
dcol(struct view *v, const char *s)
{
	double x;

	if (s && s[0] == '#' && strlen(s) == 7)
		return 0x1000000u | (uint32_t)strtoul(s + 1, 0, 16);
	x = s ? fnum(s) : NAN;
	return isnan(x) ? fcol(v, 0) : cmap(v->cm, x);
}

static void
fcanv(struct view *v, const struct rec *r)
{
	static const char *on[] = {"point", "line", "rect", "fill", "circle", "disc", "text", 0};
	static const int na[] = {2, 4, 4, 4, 3, 3, 2};
	struct canv *c = v->priv;
	struct dop *d;
	const char *op;
	int i, k;

	if (!riskey(r, "draw") || r->nf < 4)
		return;
	if (!c) {
		c = v->priv = xalloc(sizeof *c);
		for (i = 0; i < 2; i++) {
			c->d[i] = xalloc(8192 * sizeof *c->d[i]);
			c->r[i][2] = c->r[i][3] = 1;
		}
	}
	op = r->f[3];
	if (!strcmp(op, "clear")) {
		c->n[0] = 0;
		return;
	}
	if (!strcmp(op, "show")) {
		memcpy(c->d[1], c->d[0], c->n[0] * sizeof *c->d[0]);
		c->n[1] = c->n[0];
		memcpy(c->r[1], c->r[0], sizeof c->r[0]);
		c->shown = 1;
		return;
	}
	if (!strcmp(op, "range")) {
		for (i = 0; i < 4; i++)
			c->r[0][i] = rnum(r, 4 + i);
		return;
	}
	for (k = 0; on[k] && strcmp(on[k], op); k++)
		;
	if (!on[k])
		return;
	if (c->n[0] == 8192) {
		c->over++;
		return;
	}
	d = &c->d[0][c->n[0]];
	d->op = k;
	for (i = 0; i < na[k]; i++) {
		d->a[i] = rnum(r, 4 + i);
		if (!isfinite(d->a[i]))
			return;
	}
	if (k == 6) {
		char b[LMAX];
		size_t l = unesc(b, sizeof b, r->nf > 6 ? r->f[6] : "");
		b[l < sizeof b ? l : sizeof b - 1] = 0;
		scpy(d->s, b, sizeof d->s);
		i++;
	}
	d->c = dcol(v, 4 + i < r->nf ? r->f[4 + i] : 0);
	c->n[0]++;
}

static void
rcanv(struct view *v)
{
	struct canv *c = v->priv;

	if (c) {
		free(c->d[0]);
		free(c->d[1]);
	}
	free(c);
	v->priv = 0;
}

static void
dcanv(struct view *v)
{
	struct fb *f = &v->fb;
	struct canv *c = v->priv;
	struct plot p;
	struct dop *d;
	int i, k;
	double x0, y0, x1, y1;

	if (!c) {
		vsay(v, "No draw records. This view shows what a program draws: radscope run prog.rad | radscope view canvas");
		return;
	}
	k = c->shown;
	body(v, &p);
	p.ax.lo = c->r[k][0];
	p.ay.lo = c->r[k][1];
	p.ax.hi = c->r[k][2];
	p.ay.hi = c->r[k][3];
	if (!(p.ax.hi != p.ax.lo) || !(p.ay.hi != p.ay.lo)) {
		vsay(v, "The program set an empty range.");
		return;
	}
	clipto(&p);
	for (i = 0; i < c->n[k]; i++) {
		d = &c->d[k][i];
		x0 = plx(&p, d->a[0]);
		y0 = ply(&p, d->a[1]);
		x1 = plx(&p, d->a[2]);
		y1 = ply(&p, d->a[3]);
		switch (d->op) {
		case 0: fbset(f, x0 < 0 || x0 > 1e6 ? -1 : (int)x0, y0 < 0 || y0 > 1e6 ? -1 : (int)y0, d->c); break;
		case 1: fbline(f, x0, y0, x1, y1, d->c); break;
		case 2: fbrect(f, x0, y0, x1, y1, d->c); break;
		case 3: fbfill(f, x0, y0, x1, y1, d->c); break;
		case 4: case 5: fbcirc(f, x0, y0, fabs(plx(&p, d->a[0] + d->a[2]) - x0), d->c, d->op == 5); break;
		default:
			if (fabs(x0) < 1e6 && fabs(y0) < 1e6)
				fbtext(f, (int)floor(x0 / f->sx), (int)floor(y0 / f->sy), d->c, 0, "%s", d->s);
		}
	}
	unclip(&p);
	if (c->over)
		fbtext(f, 0, f->rows - 1, RGB(220, 110, 110), 0, "%ld operations beyond 8192 not drawn", c->over);
}

static const unsigned char font[95][5] = {
	{0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x5f, 0x00, 0x00}, {0x00, 0x07, 0x00, 0x07, 0x00}, {0x14, 0x7f, 0x14, 0x7f, 0x14},
	{0x24, 0x2a, 0x7f, 0x2a, 0x12}, {0x23, 0x13, 0x08, 0x64, 0x62}, {0x36, 0x49, 0x56, 0x20, 0x50}, {0x00, 0x00, 0x07, 0x00, 0x00},
	{0x00, 0x1c, 0x22, 0x41, 0x00}, {0x00, 0x41, 0x22, 0x1c, 0x00}, {0x14, 0x08, 0x3e, 0x08, 0x14}, {0x08, 0x08, 0x3e, 0x08, 0x08},
	{0x00, 0x80, 0x60, 0x00, 0x00}, {0x08, 0x08, 0x08, 0x08, 0x08}, {0x00, 0x00, 0x40, 0x00, 0x00}, {0x20, 0x10, 0x08, 0x04, 0x02},
	{0x3e, 0x51, 0x49, 0x45, 0x3e}, {0x00, 0x42, 0x7f, 0x40, 0x00}, {0x42, 0x61, 0x51, 0x49, 0x46}, {0x21, 0x41, 0x45, 0x4b, 0x31},
	{0x18, 0x14, 0x12, 0x7f, 0x10}, {0x27, 0x45, 0x45, 0x45, 0x39}, {0x3c, 0x4a, 0x49, 0x49, 0x30}, {0x01, 0x71, 0x09, 0x05, 0x03},
	{0x36, 0x49, 0x49, 0x49, 0x36}, {0x06, 0x49, 0x49, 0x29, 0x1e}, {0x00, 0x00, 0x24, 0x00, 0x00}, {0x00, 0x80, 0x64, 0x00, 0x00},
	{0x08, 0x14, 0x22, 0x41, 0x00}, {0x14, 0x14, 0x14, 0x14, 0x14}, {0x00, 0x41, 0x22, 0x14, 0x08}, {0x02, 0x01, 0x51, 0x09, 0x06},
	{0x3e, 0x41, 0x5d, 0x55, 0x1e}, {0x7e, 0x11, 0x11, 0x11, 0x7e}, {0x7f, 0x49, 0x49, 0x49, 0x36}, {0x3e, 0x41, 0x41, 0x41, 0x22},
	{0x7f, 0x41, 0x41, 0x41, 0x3e}, {0x7f, 0x49, 0x49, 0x49, 0x41}, {0x7f, 0x09, 0x09, 0x09, 0x01}, {0x3e, 0x41, 0x49, 0x49, 0x7a},
	{0x7f, 0x08, 0x08, 0x08, 0x7f}, {0x00, 0x41, 0x7f, 0x41, 0x00}, {0x20, 0x40, 0x41, 0x3f, 0x01}, {0x7f, 0x08, 0x14, 0x22, 0x41},
	{0x7f, 0x40, 0x40, 0x40, 0x40}, {0x7f, 0x02, 0x0c, 0x02, 0x7f}, {0x7f, 0x04, 0x08, 0x10, 0x7f}, {0x3e, 0x41, 0x41, 0x41, 0x3e},
	{0x7f, 0x09, 0x09, 0x09, 0x06}, {0x3e, 0x41, 0x51, 0x21, 0x5e}, {0x7f, 0x09, 0x19, 0x29, 0x46}, {0x46, 0x49, 0x49, 0x49, 0x31},
	{0x01, 0x01, 0x7f, 0x01, 0x01}, {0x3f, 0x40, 0x40, 0x40, 0x3f}, {0x1f, 0x20, 0x40, 0x20, 0x1f}, {0x3f, 0x40, 0x38, 0x40, 0x3f},
	{0x63, 0x14, 0x08, 0x14, 0x63}, {0x07, 0x08, 0x70, 0x08, 0x07}, {0x61, 0x51, 0x49, 0x45, 0x43}, {0x00, 0x7f, 0x41, 0x41, 0x00},
	{0x02, 0x04, 0x08, 0x10, 0x20}, {0x00, 0x41, 0x41, 0x7f, 0x00}, {0x04, 0x02, 0x01, 0x02, 0x04}, {0x40, 0x40, 0x40, 0x40, 0x40},
	{0x00, 0x01, 0x02, 0x04, 0x00}, {0x20, 0x54, 0x54, 0x54, 0x78}, {0x7f, 0x48, 0x44, 0x44, 0x38}, {0x38, 0x44, 0x44, 0x44, 0x28},
	{0x38, 0x44, 0x44, 0x48, 0x7f}, {0x38, 0x54, 0x54, 0x54, 0x18}, {0x00, 0x08, 0x7e, 0x09, 0x02}, {0x18, 0xa4, 0xa4, 0xa4, 0x7c},
	{0x7f, 0x08, 0x04, 0x04, 0x78}, {0x00, 0x00, 0x7d, 0x00, 0x00}, {0x00, 0x80, 0x84, 0x7d, 0x00}, {0x00, 0x7f, 0x10, 0x28, 0x44},
	{0x00, 0x00, 0x7f, 0x00, 0x00}, {0x7c, 0x04, 0x78, 0x04, 0x78}, {0x7c, 0x08, 0x04, 0x04, 0x78}, {0x38, 0x44, 0x44, 0x44, 0x38},
	{0xfc, 0x24, 0x24, 0x24, 0x18}, {0x18, 0x24, 0x24, 0x24, 0xfc}, {0x00, 0x7c, 0x08, 0x04, 0x04}, {0x48, 0x54, 0x54, 0x54, 0x24},
	{0x00, 0x04, 0x3f, 0x44, 0x40}, {0x3c, 0x40, 0x40, 0x20, 0x7c}, {0x1c, 0x20, 0x40, 0x20, 0x1c}, {0x3c, 0x40, 0x30, 0x40, 0x3c},
	{0x44, 0x28, 0x10, 0x28, 0x44}, {0x1c, 0xa0, 0xa0, 0xa0, 0x7c}, {0x44, 0x64, 0x54, 0x4c, 0x44}, {0x00, 0x08, 0x36, 0x41, 0x00},
	{0x00, 0x00, 0x7f, 0x00, 0x00}, {0x00, 0x41, 0x36, 0x08, 0x00}, {0x08, 0x04, 0x08, 0x10, 0x08}
};

enum { PLOW, PSAME, PHIGH, PMUCH, PLEARN, PNONE, PN };
#define PRING 4096
#define PHYS 1.4
#define PSIG 1e-6
#define PCONF 0.9999

struct simp {
	char src[64];
	struct {
		char name[64];
		int sim;
		int64_t per;
	} ses[16];
	int ns;
	struct base b;
	struct seq q;
	double hr, dt;
	int armed, ck, up;
	int64_t n[PRING], us[PRING], wn, wus;
	int head, cnt;
	int64_t last, idle, fresh;
	int any, st;
};

static struct {
	double low, high, much, stale;
} po;

struct para {
	const char *l[16];
	int n[16], nl, pw, ph, h;
};

static double
pnum(struct view *v, const char *k, double d)
{
	const char *s = vopt(v, k);

	return s ? num(s) : d;
}

static void
pcut(struct simp *p, int k)
{
	for (; p->cnt > k; p->cnt--) {
		p->wn -= p->n[p->head];
		p->wus -= p->us[p->head];
		p->head = (p->head + 1) % PRING;
	}
}

static void
pclear(struct simp *p)
{
	pcut(p, 0);
	p->ck = p->up = 0;
	p->fresh = 0;
	p->q.s = 0;
	p->st = PSAME;
}

static int
pses(struct simp *p, const char *name, int add)
{
	int i;

	for (i = 0; i < p->ns && strncmp(p->ses[i].name, name, sizeof p->ses[i].name - 1); i++)
		;
	if (i < p->ns || !add)
		return i < p->ns ? i : -1;
	if (p->ns == LEN(p->ses))
		return -1;
	memset(&p->ses[i], 0, sizeof p->ses[i]);
	scpy(p->ses[i].name, name, sizeof p->ses[i].name);
	p->ses[i].sim = -1;
	return p->ns++;
}

static void
plearn(struct view *v, struct simp *p)
{
	pclear(p);
	baseinit(&p->b, 60, v->learn, 86400, 0.001);
	p->armed = p->any = 0;
	p->idle = 0;
	p->dt = 0;
}

static double
plimit(struct simp *p)
{
	int i = pses(p, p->src, 0);
	double s = po.stale * US, q = i < 0 ? 0 : 3.0 * p->ses[i].per;

	return s > q ? s : q;
}

static void
pchange(struct simp *p)
{
	double w = 5 * US, rn = 0, ru = 0, on, ou, f, e;
	int i, k;

	for (i = 1; i < p->cnt; i++) {
		k = (p->head + p->cnt - i) % PRING;
		rn += p->n[k];
		ru += p->us[k];
		if (ru < w)
			continue;
		w = ru * 2;
		on = p->wn - rn;
		ou = p->wus - ru;
		f = ru / (ru + ou);
		e = p->wn * f;
		if (fabs(rn - e) < 4 * sqrt(e * (1 - f)))
			continue;
		if (pratio(rn, ru, on, ou) < PSIG || pratio(on, ou, rn, ru) < PSIG) {
			pcut(p, i);
			p->ck = p->ck > i ? i : p->ck;
			p->up = p->up >= i ? 0 : p->up;
			return;
		}
	}
}

static int
above(double n, double e, double lim)
{
	return n >= lim * e && plo(n, PCONF) >= lim / PHYS * e;
}

static int
below(double n, double e, double lim)
{
	return n <= lim * e && phi(n, PCONF) <= lim * PHYS * e;
}

static void
prise(struct simp *p, double r0)
{
	double n = 0, us = 0;
	int i, k;

	for (i = 1; i <= p->up; i++) {
		k = (p->head + p->cnt - i) % PRING;
		n += p->n[k];
		us += p->us[k];
	}
	if (above(n, r0 * us / US, po.high))
		pcut(p, p->up);
	else if (!below(n, r0 * us / US, po.high / PHYS))
		return;
	p->up = 0;
}

static void
plevel(struct simp *p, double r0, int64_t n, int64_t us)
{
	double lo = po.low, y = po.high, r = po.much, e, x, N;

	if (!p->armed || fabs(r0 / p->hr - 1) > 0.05) {
		x = p->armed ? p->q.s : 0;
		seqinit(&p->q, r0, y, 0, seqh(r0, y, p->dt, 0, 0.01));
		p->q.s = x;
		p->hr = r0;
		p->armed = 1;
	}
	p->q.r0 = r0;
	p->ck++;
	p->up += p->up > 0;
	if (seqfeed(&p->q, n, us)) {
		if (!p->up)
			p->up = p->ck;
		p->ck = 0;
	} else if (p->q.s <= 0)
		p->ck = 0;
	if (p->st >= PHIGH || p->up >= p->cnt)
		p->up = 0;
	if (p->up)
		prise(p, r0);
	pchange(p);
	N = p->wn;
	e = r0 * p->wus / US;
	if (p->st == PMUCH && below(N, e, r / PHYS))
		p->st = PHIGH;
	if (p->st == PHIGH && below(N, e, y / PHYS))
		p->st = PSAME;
	if (p->st == PLOW && above(N, e, lo * PHYS))
		p->st = PSAME;
	if (p->st == PSAME && below(N, e, lo))
		p->st = PLOW;
	if (p->st < PHIGH && above(N, e, y))
		p->st = PHIGH;
	if (p->st == PHIGH && above(N, e, r))
		p->st = PMUCH;
}

static void
fsimp(struct view *v, const struct rec *r)
{
	struct simp *p = v->priv;
	const char *m;
	int i, k;
	int64_t n, us;
	double lim, r0;

	if (!p) {
		p = v->priv = xalloc(sizeof *p);
		p->last = NOTIME;
		scpy(p->src, vopt(v, "src") ? vopt(v, "src") : "", sizeof p->src);
		plearn(v, p);
	}
	if (riskey(r, "session")) {
		i = pses(p, r->f[1], 1);
		if (i < 0)
			return;
		m = rget(r, "mode");
		k = m && !strcmp(m, "sim");
		if (!strcmp(p->ses[i].name, p->src)) {
			if (p->ses[i].sim != k)
				plearn(v, p);
			pclear(p);
		}
		p->ses[i].sim = k;
		lim = rval(r, "period_us");
		p->ses[i].per = lim > 0 && lim < 1e12 ? (int64_t)lim : 0;
		return;
	}
	if (p->src[0] && strcmp(p->src, r->f[1]))
		return;
	if (p->src[0] && (riskey(r, "gap") || riskey(r, "reset"))) {
		pclear(p);
		return;
	}
	if (!riskey(r, "dpc"))
		return;
	n = rint64(r, "n");
	us = rint64(r, "us");
	if (n < 0 || us <= 0)
		return;
	if (!p->src[0])
		scpy(p->src, r->f[1], sizeof p->src);
	lim = plimit(p);
	if (us > lim || (p->last != NOTIME && (r->t - p->last) * 1000.0 > lim))
		pclear(p);
	p->last = r->t;
	if (us > lim)
		return;
	if (!p->any && !n) {
		p->idle += us;
		return;
	}
	p->any = 1;
	if (p->cnt == PRING)
		pcut(p, PRING - 1);
	i = (p->head + p->cnt++) % PRING;
	p->n[i] = n;
	p->us[i] = us;
	p->wn += n;
	p->wus += us;
	p->fresh += us;
	if (!(p->dt > 0))
		p->dt = us / US;
	r0 = baserate(&p->b);
	while (p->cnt > 1 && p->wus - p->us[p->head] >= (r0 > 0 && r0 * 300 < 400 ? 400 / r0 : 300) * US)
		pcut(p, p->cnt - 1);
	if (r0 > 0)
		plevel(p, r0, n, us);
	basefeed(&p->b, n, us);
}

static void
rsimp(struct view *v)
{
	free(v->priv);
	v->priv = 0;
}

static int
psim(struct simp *p)
{
	int i = p ? pses(p, p->src, 0) : -1;

	return i >= 0 && p->ses[i].sim == 1;
}

static int
pstate(struct view *v, struct simp *p, double *x)
{
	double lo = po.low, y = po.high, r = po.much, r0, e;
	int64_t now = v->now;

	if (!p || p->last == NOTIME)
		return PNONE;
	if (v->ipc && !psim(p)) {
		if (v->clk == NOTIME)
			return PNONE;
		now = v->clk;
	}
	if ((now - p->last) * 1000.0 > plimit(p) || (!p->any && p->idle > 600 * US))
		return PNONE;
	r0 = baserate(&p->b);
	if (!(r0 > 0))
		return PLEARN;
	e = r0 * p->wus / US;
	if (p->st <= PSAME && (p->fresh < 10 * US || r0 * p->fresh / US < 5))
		return PNONE;
	*x = p->st == PSAME ? (p->wn + 20) / (e + 20) : p->wn / e;
	switch (p->st) {
	case PLOW: *x = *x > lo * 0.95 ? lo * 0.95 : *x; break;
	case PSAME: *x = *x < lo * 1.05 ? lo * 1.05 : *x > y * 0.95 ? y * 0.95 : *x; break;
	case PHIGH: *x = *x < y * 1.05 ? y * 1.05 : *x > r * 0.95 ? r * 0.95 : *x; break;
	default: *x = *x < r * 1.05 ? r * 1.05 : *x;
	}
	return p->st;
}

static int
gspan(int c, int *a)
{
	const unsigned char *g = font[c - 32];
	int i = 0, j = 5;

	if (c == ' ')
		return *a = 0, 2;
	for (; i < 4 && !g[i]; i++)
		;
	for (; j > i + 1 && !g[j - 1]; j--)
		;
	*a = i;
	return j - i;
}

static int
bwidth(const char *s, int n)
{
	int i, a, w = 0;

	for (i = 0; i < n; i++)
		w += gspan(s[i], &a) + 1;
	return w ? w - 1 : 0;
}

static int
ulen(const char *s, int n)
{
	const char *e = s + n;
	int k = 0;

	while (s < e) {
		u8get(&s);
		k++;
	}
	return k;
}

static int
wrap(struct para *q, const char *s, int w, int big)
{
	const char *e, *l;
	int n;

	for (q->nl = 0; *s; ) {
		for (e = s, l = 0; ; e++) {
			if (*e && *e != ' ' && *e != '\n')
				continue;
			n = (int)(e - s);
			if ((big ? bwidth(s, n) : ulen(s, n)) > w)
				break;
			l = e;
			if (*e != ' ')
				break;
		}
		if (!l || q->nl == LEN(q->l))
			return -1;
		q->l[q->nl] = s;
		q->n[q->nl++] = (int)(l - s);
		s = l + (*l != 0);
	}
	return 0;
}

static int
fitp(struct view *v, struct para *q, const char *s, int cols, int rows, int big)
{
	struct fb *f = &v->fb;
	struct para t;
	int pw, ph, st = f->mode == MASCII ? 2 : 1, h;
	double a, best = 0;
	const char *c;

	for (c = s; *c; c++)
		if ((unsigned char)*c >= 127 || (*c < 32 && *c != '\n'))
			big = 0;
	memset(q, 0, sizeof *q);
	for (ph = st; big && 8 * ph <= rows * f->sy; ph += st)
		for (pw = 1; pw <= ph * 2; pw++) {
			a = (double)pw / f->sx / (ph * f->asp / 2);
			if (a < 0.49 || a > 1.01 || pw * ph <= best)
				continue;
			if (wrap(&t, s, cols * f->sx / pw, 1))
				continue;
			h = ((9 * t.nl - 1) * ph + f->sy - 1) / f->sy;
			if (h > rows)
				continue;
			best = pw * ph;
			*q = t;
			q->pw = pw;
			q->ph = ph;
			q->h = h;
		}
	if (best > 0)
		return 0;
	if (wrap(q, s, cols, 0) || q->nl > rows)
		return -1;
	q->h = q->nl;
	return 0;
}

static void
pbox(struct view *v, int x0, int y0, int x1, int y1, uint32_t c, int ch)
{
	struct fb *f = &v->fb;
	int x, y;

	if (x1 <= x0 || y1 <= y0)
		return;
	if (f->mode != MASCII) {
		fbfill(f, x0, y0, x1 - 1, y1 - 1, c);
		return;
	}
	for (y = y0 / 2; y < (y1 + 1) / 2; y++)
		for (x = x0; x < x1; x++)
			fbputc(f, x, y, ch, c, 0);
}

static void
bigt(struct view *v, const struct para *q, int x, int y, int w, uint32_t c, uint32_t bg)
{
	struct fb *f = &v->fb;
	int i, j, k, b, a, n, px;

	for (i = 0; i < q->nl; i++) {
		if (!q->pw) {
			n = ulen(q->l[i], q->n[i]);
			px = x + (w - n) / 2;
			fbtext(f, px, y + i, c, bg, "%.*s", q->n[i], q->l[i]);
			continue;
		}
		px = x * f->sx + (w * f->sx - bwidth(q->l[i], q->n[i]) * q->pw) / 2;
		for (j = 0; j < q->n[i]; j++) {
			n = gspan(q->l[i][j], &a);
			for (k = 0; k < n && q->l[i][j] != ' '; k++)
				for (b = 0; b < 8; b++)
					if (font[q->l[i][j] - 32][a + k] >> b & 1)
						pbox(v, px + k * q->pw, y * f->sy + (i * 9 + b) * q->ph, px + (k + 1) * q->pw, y * f->sy + (i * 9 + b + 1) * q->ph, c, '#');
			px += (n + 1) * q->pw;
		}
	}
}

static void
parrow(struct view *v, int x, int y, int h, int room)
{
	struct fb *f = &v->fb;
	int s = f->mode == MASCII ? 2 : 1, n = h * f->sy / 5 / s, w, i, k;

	n = n < 2 ? 2 : n;
	w = (int)(n * s * f->asp * f->sx / f->sy + 0.5);
	w = w < 2 ? 2 : w;
	w = w > room * f->sx / 2 ? room * f->sx / 2 : w;
	y = y / s * s;
	for (i = 0; i < 2 * w; i++) {
		k = i < w ? i * n / w : n / 3;
		pbox(v, x * f->sx + i, y - k * s, x * f->sx + i + 1, y + (k + 1) * s, RGB(255, 255, 255), '<');
	}
}

static void
pscale(struct view *v, int st, double x, int y, int h, int known)
{
	static const uint32_t col[] = {RGB(0, 170, 60), RGB(240, 200, 0), RGB(215, 35, 35)};
	struct fb *f = &v->fb;
	double lim[4], lo = po.low, a, b;
	int w = (int)(h * f->asp * 0.4), x0, r, i, k, u, c, big;
	uint32_t g;
	struct para q;

	lim[1] = po.high;
	lim[2] = po.much;
	lim[0] = lim[1] / 10 < lo / 2.5 ? lim[1] / 10 : lo / 2.5;
	lim[3] = lim[2] * 5;
	a = log(lim[0]);
	b = log(lim[3]) - a;
	w = w > f->cols / 3 ? f->cols / 3 : w;
	w = w < 3 ? 3 : w;
	x0 = (f->cols - w) / 2;
	u = y + (int)((1 - (log(1) - a) / b) * h);
	for (r = y; r < y + h; r++) {
		for (i = 1, k = 0; i < 3; i++)
			k += (y + h - r - 0.5) / h > (log(lim[i]) - a) / b;
		g = st == PNONE ? RGB(140, 140, 140) : col[k];
		k = st == PNONE ? 0 : k;
		for (i = x0; i < x0 + w; i++)
			if (f->mode == MASCII)
				fbputc(f, i, r, st == PNONE ? ':' : ".+#"[k], g, 0);
			else if (v->depth == DMONO)
				fbputc(f, i, r, 0x2591 + k, g, 0);
			else
				fbfill(f, i * f->sx, r * f->sy, (i + 1) * f->sx - 1, (r + 1) * f->sy - 1, g);
	}
	if (st <= PMUCH) {
		x = (log(x) - a) / b;
		x = !(x > 0.08) ? 0.08 : x > 0.92 ? 0.92 : x;
		fbclip(f, 0, y, f->cols, h + 1);
		parrow(v, x0 + w + 1, (int)((y + (1 - x) * h) * f->sy), h, f->cols - x0 - w - 2);
		fbclip(f, 0, 0, f->cols, f->rows);
	}
	if (!known)
		return;
	k = x0 - 3;
	big = h >= 10 && !fitp(v, &q, "usual", k - 1, h / 3 < 4 ? 4 : h / 3, 1) && q.pw;
	c = big ? (bwidth("usual", 5) * q.pw + f->sx - 1) / f->sx : 5;
	for (i = x0 - 2; i < x0 + w; i++)
		fbputc(f, i, u, 0x2501, RGB(255, 255, 255), 0);
	if (big) {
		i = u - q.h / 2;
		bigt(v, &q, k - c, i < y ? y : i, c, RGB(255, 255, 255), 0);
	} else if (c <= k)
		fbtext(f, k - c, u, RGB(255, 255, 255), 0, "usual");
}

static void
dsimp(struct view *v)
{
	static const char prac[] = "PRACTICE - not real readings";
	static const uint32_t col[] = {RGB(255, 255, 255), RGB(0, 210, 80), RGB(255, 215, 0), RGB(255, 90, 80), RGB(255, 255, 255), RGB(255, 255, 255)};
	struct fb *f = &v->fb;
	struct simp *p = v->priv;
	const char *who = vopt(v, "contact");
	char red[300];
	const char *say[PN] = {
		"Lower than usual.\nThe counter may need checking.", "Same as usual", "Higher than usual", red, "Learning what is usual here", "No reading right now"
	};
	struct para q[PN], t;
	int i, n, st, ph = 0, th = 0, room, h, bad = 0;
	double x = 1;

	who = who && who[strspn(who, " ")] ? who : "the person who runs this";
	n = (int)strlen(who);
	n -= n > 1 && who[n - 1] == '.';
	snprintf(red, sizeof red, "Much higher than usual.\nTell %.*s.", n > 200 ? 200 : n, who);
	st = pstate(v, p, &x);
	memset(&t, 0, sizeof t);
	if (psim(p)) {
		bad = fitp(v, &t, prac, f->cols, f->rows / 8 < 1 ? 1 : f->rows / 8, 1) && fitp(v, &t, prac, f->cols, f->rows, 0);
		ph = t.h;
	}
	room = f->rows - ph;
	for (i = 0; i < PN; i++) {
		if (fitp(v, &q[i], say[i], f->cols, f->rows * 2 / 5 > room ? room : f->rows * 2 / 5, 1))
			n = fitp(v, &q[i], say[i], f->cols, room, 0);
		else
			n = 0;
		bad |= i == st && n;
		th = !n && q[i].h > th ? q[i].h : th;
	}
	if (bad) {
		if (!fitp(v, &t, "Window too small", f->cols, f->rows, 0))
			bigt(v, &t, 0, (f->rows - t.h) / 2, f->cols, RGB(255, 255, 255), 0);
		return;
	}
	if (ph)
		bigt(v, &t, 0, 0, f->cols, t.pw ? RGB(120, 200, 255) : RGB(255, 255, 255), RGB(0, 70, 190));
	h = room - th - 1 - (ph && room - th > 8);
	if (h < 5) {
		bigt(v, &q[st], 0, ph + (room - q[st].h) / 2, f->cols, col[st], 0);
		return;
	}
	pscale(v, st, x, f->rows - th - 1 - h, h, p && baserate(&p->b) > 0);
	bigt(v, &q[st], 0, f->rows - th + (th - q[st].h) / 2, f->cols, col[st], 0);
}

static void
optsimp(struct view *v)
{
	static const char *ok[] = {"low", "high", "much", "stale", "contact", "src"};
	double lo, y, r;
	int i, k;

	po.low = lo = pnum(v, "low", 0.5);
	po.high = y = pnum(v, "high", 2);
	po.much = r = pnum(v, "much", 10);
	po.stale = pnum(v, "stale", 30);

	for (i = 0; i < v->nopt; i++) {
		for (k = 0; k < LEN(ok) && (strncmp(v->opt[i], ok[k], strlen(ok[k])) || v->opt[i][strlen(ok[k])] != '='); k++)
			;
		if (k == LEN(ok))
			die(EUSE, "simple has no option %s; it has low, high, much, stale, contact, src", v->opt[i]);
	}
	if (!(lo > 0 && lo * PHYS < 1 && y > 1 && y * PHYS < r && r < 1e6))
		die(EUSE, "simple needs 0 < low < 0.7, high > 1 and much > 1.4 * high");
	if (!(po.stale >= 1 && po.stale <= 3600))
		die(EUSE, "stale must be between 1 and 3600 seconds");
	if (v->learn < 0)
		v->learn = 3600;
	if (!(v->learn >= 60))
		die(EUSE, "simple must learn for at least 60 s");
}

#define CNT "dpc", 0, "n,us", 0, 0
#define LX 1
#define LY 2
static const struct vtype types[] = {
	{"strip", "lines over time with band and baseline", CNT, 60, 0, 6e7, LY, 0, dstrip, 0, 0, 0},
	{"area", "filled line over time", CNT, 60, 0, 6e7, LY, 0, dstrip, 0, 0, 0},
	{"bar", "bars over time, or totals per group with -g (-o last: newest value)", CNT, 60, 0, 6e7, 0, 0, dbar, 0, 0, 0},
	{"num", "one value in large digits", CNT, 0, 60, 6e7, 0, 1, dnum, 0, 0, 0},
	{"hist", "distribution and prediction", CNT, 10, 0, 6e7, LX | LY, 1, dhist, 0, 0, 0},
	{"scatter", "second field against first", 0, 0, 0, 0, 0, 0, 0, 0, LX | LY, 1, dscatter, 0, 0, 0},
	{"density", "second field against first as counts in bins", 0, 0, 0, 0, 0, 0, 0, 0, LX | LY, 1, dscatter, 0, 0, 0},
	{"rain", "events falling as they arrive", "pulse", 0, 0, 0, "time-$age_us/1e6", 0, 60, 0, 0, 0, drain, 0, 0, 0},
	{"raster", "events in rows of one period, or one row per group", "pulse", 0, 0, 0, "time-$age_us/1e6", 10, 0, 0, 0, 0, draster, 0, 0, 0},
	{"heat", "value distribution against time, or group against time", CNT, 600, 0, 6e7, 0, 0, dheat, 0, 0, 0},
	{"calendar", "day against time of day", CNT, 3600, 0, 6e7, 0, 0, dcal, 0, 0, 0},
	{"polar", "value by phase of a period -P", CNT, 0, 0, 6e7, 0, 1, dpolar, 0, 0, 0},
	{"parallel", "parallel coordinates", 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, dpar, 0, 0, 0},
	{"treemap", "rectangles by value, newest per group (-o sum: total)", 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, dtree, 0, 0, 0},
	{"spectrum", "power against frequency", CNT, 10, 0, 6e7, LX | LY, 1, dspec, 0, 0, 0},
	{"waterfall", "power against frequency and time", CNT, 10, 0, 6e7, 0, 0, dspec, 0, 0, 0},
	{"recur", "recurrence plot", CNT, 60, 0, 6e7, 0, 1, drecur, 0, 0, 0},
	{"corr", "autocorrelation", CNT, 10, 0, 6e7, 0, 1, dcorr, 0, 0, 0},
	{"disp", "index of dispersion against interval length", CNT, 10, 0, 6e7, LY, 1, ddisp, 0, 0, 0},
	{"table", "newest record per group", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, dtab, ftab, 0, rtab},
	{"raw", "records as they are", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, dlines, fraw, 0, 0},
	{"log", "events in readable form", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, dlines, flog, 0, 0},
	{"health", "state of the sources", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, dhealth, fhealth, 0, rtab},
	{"canvas", "draw records of a program", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, dcanv, fcanv, 0, rcanv},
	{"simple", "level against the usual one, for people without training", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, dsimp, fsimp, 0, rsimp},
	{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}
};

const char *const vnames[] = {
	"strip", "area", "bar", "num", "hist", "scatter", "density", "rain", "raster", "heat", "calendar", "polar", "parallel", "treemap",
	"spectrum", "waterfall", "recur", "corr", "disp", "table", "raw", "log", "health", "canvas", "simple", "grid", "map", 0
};

static void
render(struct view *v, struct cell *out)
{
	struct fb *f = &v->fb;
	char b[LMAX], tg[64];
	int n, w;

	fbclear(f);
	v->vt->draw(v);
	fbclip(f, 0, 0, f->cols, f->rows);
	if (v->vt->draw == dsimp) {
		fbcells(f, out);
		for (n = 0; v->depth != DMONO && n < f->cols * f->rows; n++)
			out[n].bg = out[n].bg ? out[n].bg : RGB(0, 0, 0);
		return;
	}
	for (n = 0; n < f->cols; n++)
		fbputc(f, n, 0, ' ', 0, 0);
	if (v->title)
		scpy(b, v->title, sizeof b);
	else
		snprintf(b, sizeof b, "%s %s%s%s%s%s", v->vt->name, v->key ? v->key : "", v->key && v->f ? " " : "", v->f ? v->f : "", v->grp ? " by " : "", v->grp ? v->grp : "");
	snprintf(tg, sizeof tg, "%s%s%s%s", v->drop || v->catlost ? "OLDEST DROPPED " : "", v->sel0 != NOTIME && v->vt->dist ? "SELECTION " : "", v->sim ? "SIMULATED" : "", v->sim && v->live ? "+" : "");
	w = (int)strlen(tg);
	fbtext(f, 0, 0, CTXT, 0, "%.*s", f->cols - w - 1 < 0 ? 0 : f->cols - w - 1, b);
	fbtext(f, f->cols - w, 0, RGB(240, 200, 60), 0, "%s", tg);
	fbcells(f, out);
}

static int
onkey(struct view *v, const char *k)
{
	double span;
	int64_t a, b;

	if (v->vt->onkey && v->vt->onkey(v, k))
		return 1;
	span = v->win > 0 ? v->win : range(v, &a, &b) ? (b - a) / US : 60;
	if (!strcmp(k, "+"))
		v->win = span / 2 < 0.01 ? 0.01 : span / 2;
	else if (!strcmp(k, "-"))
		v->win = span * 2 > 1e9 ? 1e9 : span * 2;
	else if (!strcmp(k, "h"))
		v->off += span / 4;
	else if (!strcmp(k, "l"))
		v->off = v->off > span / 4 ? v->off - span / 4 : 0;
	else if (!strcmp(k, "0")) {
		v->win = v->win0;
		v->off = 0;
		v->scroll = 0;
	} else if (!strcmp(k, "k"))
		v->scroll += v->scroll < LNS;
	else if (!strcmp(k, "j"))
		v->scroll -= v->scroll > 0;
	else if (!strcmp(k, "c"))
		v->cur = NOTIME;
	else if (!strcmp(k, "[") || !strcmp(k, "]")) {
		if (v->cur == NOTIME)
			v->cur = v->last;
		if (v->cur != NOTIME)
			v->cur += llround((k[0] == '[' ? -1 : 1) * span * 1000 / 50);
	} else
		return 0;
	return 1;
}

static const char hview[] =
	"usage: radscope view <type> [options] [spec]\n"
	"draw a stream; spec is a file, a socket, - or !command, default standard input\n"
	"  -f list    field expressions, e.g. f4 or 4-6 or n,us or '$a*2'\n"
	"  -k key     only records of this key      -F expr   only records where true\n"
	"  -g expr    group                         -e expr   event time in seconds\n"
	"  -c x       colour: expression or #rrggbb,...   -M map  viridis, grey, inferno\n"
	"  -p secs    bin length                    -w secs   visible period, 0 all\n"
	"  -r scale   fields 1 and 2 are count and duration; show scale*sum/sum; 0 off\n"
	"  -a conf    confidence of the band, default 0.95\n"
	"  -b secs    learn a baseline from this much data, default 3600, 0 off\n"
	"  -x lo:hi   -y lo:hi   axis ranges        -L x|y|xy logarithmic axes\n"
	"  -l x[,y]   axis labels                   -t text   title\n"
	"  -n bins    -D none|poisson|exp|normal    -d        differences (hist)\n"
	"  -P secs    period of polar               -E eps    tolerance of recur\n"
	"  -N max     samples kept, default 65536   -o opt[=x] option of the type\n"
	"  -m mode    ascii, half, quad, braille    -C depth  mono, 16, 256, true\n"
	"  -s CxR     size                          -A ratio  height/width of a character\n"
	"  -i ms      refresh interval, default 100 -U time   stop reading there\n"
	"  --dump     read everything, write the last frame as text; --cdump with colours\n"
	"  --ipc      speak the protocol of doc/view.md\n"
	"types:\n";

static void
vhelp(const char *only)
{
	const struct vtype *t;
	int k;

	for (k = 0; k < 2; k++)
		for (t = k ? geotypes : types; t->name; t++)
			if (!only || !strcmp(only, t->name)) {
				printf("  %-9s %s\n", t->name, t->desc);
				if (only) {
					printf("preset:");
					if (t->key)
						printf(" -k %s", t->key);
					if (t->flt)
						printf(" -F '%s'", t->flt);
					if (t->f)
						printf(" -f %s", t->f);
					if (t->grp)
						printf(" -g '%s'", t->grp);
					if (t->ev)
						printf(" -e '%s'", t->ev);
					if (t->scale > 0)
						printf(" -r %g", t->scale);
					if (t->p > 0)
						printf(" -p %g", t->p);
					printf(" -w %g\n", t->win);
				}
			}
}

static struct vm *
ex(const char *s, const char *what)
{
	struct vm *v;

	if (!s)
		return 0;
	v = vmload(s, strlen(s), what, what[1] == 'g' ? 2 : 1);
	if (!v)
		die(EUSE, "%s", vmerror());
	return v;
}

static int
pick(const char **n, int k, const char *s)
{
	int i;

	for (i = 0; i < k; i++)
		if (!strcmp(n[i], s))
			return i;
	die(EUSE, "unknown value %s", s);
}

static void
rng2(struct axis *a, const char *s)
{
	char b[128], *c;

	scpy(b, s, sizeof b);
	c = strchr(b + 1, ':');
	if (!c)
		die(EUSE, "range must be lo:hi");
	*c++ = 0;
	a->lo = num(b);
	a->hi = num(c);
	if (!(a->hi > a->lo))
		die(EUSE, "empty range %s", s);
}

static int
ctl(struct view *v, char *l, struct cell **prev, struct cell **cur, int *full, int64_t *end)
{
	char *f[5] = {0}, *p;
	int n = 0;

	for (p = strtok(l, "\t\n"); p && n < 5; p = strtok(0, "\t\n"))
		f[n++] = p;
	if (!n)
		return 0;
	if (!strcmp(f[0], "!quit"))
		return 1;
	if (!strcmp(f[0], "!size") && n == 3) {
		fbinit(&v->fb, atoi(f[1]), atoi(f[2]), v->fb.mode);
		free(*prev);
		free(*cur);
		*prev = xalloc((size_t)v->fb.cols * v->fb.rows * sizeof **prev);
		*cur = xalloc((size_t)v->fb.cols * v->fb.rows * sizeof **cur);
		*full = 1;
	} else if (!strcmp(f[0], "!draw") && n == 2) {
		struct cell *t;
		render(v, *cur);
		tframe(stdout, *cur, v->fb.cols, v->fb.rows, *full ? 0 : *prev, atol(f[1]), v->last == NOTIME ? 0 : v->last);
		fflush(stdout);
		t = *prev;
		*prev = *cur;
		*cur = t;
		*full = 0;
	} else if (!strcmp(f[0], "!now") && n == 2) {
		int64_t t = tparse(f[1]);
		if (t != NOTIME && (v->last == NOTIME || t >= v->last))
			v->now = t;
		v->clk = t;
	} else if (!strcmp(f[0], "!cursor") && n == 2)
		v->cur = !strcmp(f[1], "-") ? NOTIME : tparse(f[1]);
	else if (!strcmp(f[0], "!sel") && n >= 2) {
		v->sel0 = v->sel1 = NOTIME;
		if (n == 3) {
			v->sel0 = tparse(f[1]);
			v->sel1 = tparse(f[2]);
			if (v->sel0 == NOTIME || v->sel1 == NOTIME)
				v->sel0 = v->sel1 = NOTIME;
		}
	} else if (!strcmp(f[0], "!key") && n == 2) {
		int64_t c = v->cur;
		char b[32];
		onkey(v, f[1]);
		if (v->cur != c) {
			printf("T\t%s\n", v->cur == NOTIME ? "-" : tfmt(b, v->cur));
			fflush(stdout);
		}
	} else if (!strcmp(f[0], "!reset")) {
		vreset(v);
	} else if (!strcmp(f[0], "!full"))
		*full = 1;
	(void)end;
	return 0;
}

static int
drain_(struct view *v, struct lr *l, int64_t until, struct cell **prev, struct cell **cur, int *full, int ipc, int max)
{
	static struct rec r;
	char *s;
	size_t n;
	int k;

	while (max-- > 0) {
		k = lrget(l, &s, &n);
		if (k == 0)
			return 0;
		if (k == -1)
			return 1;
		if (k == -2)
			continue;
		if (n && s[0] == '!') {
			char b[256];
			if (!ipc)
				continue;
			if (n >= sizeof b)
				continue;
			memcpy(b, s, n);
			b[n] = 0;
			if (ctl(v, b, prev, cur, full, 0))
				return 0;
			continue;
		}
		if (rparse(&r, s, n))
			continue;
		if (until != NOTIME && r.t > until)
			return 0;
		feed(v, &r);
	}
	return 2;
}

int
cview(int argc, char **argv)
{
	static struct view w, *v = &w;
	static struct lr l;
	static const char *maps[] = {"viridis", "grey", "inferno"}, *dn[] = {"none", "poisson", "exp", "normal"};
	static const struct option lo[] = {{"dump", 0, 0, 1}, {"cdump", 0, 0, 2}, {"ipc", 0, 0, 3}, {"help", 0, 0, 'h'}, {0, 0, 0, 0}};
	const struct vtype *t;
	struct cell *cur = 0, *prev = 0;
	struct term tm;
	struct fd in;
	int c, i, k, out = 0, cols = 0, rows = 0, mode = -1, depth = -1, full = 1, custom = 0, ms = 100, frozen = 0, open = 1, tty, more;
	int64_t until = NOTIME, lastdraw = 0, arr = 0;
	const char *spec = "-", *lg = 0;

	if (argc < 2 || (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help"))) {
		fputs(hview, argc < 2 ? stderr : stdout);
		if (argc < 2)
			return EUSE;
		vhelp(0);
		return fin();
	}
	for (t = types; t->name && strcmp(t->name, argv[1]); t++)
		;
	if (!t->name)
		for (t = geotypes; t->name && strcmp(t->name, argv[1]); t++)
			;
	if (!t->name)
		die(EUSE, "unknown view %s; try radscope view -h", argv[1]);
	v->vt = t;
	v->scale = -1;
	v->p = v->win = -1;
	v->conf = 0.95;
	v->per = 86400;
	v->eps = -1;
	v->learn = -1;
	v->dist = -1;
	v->max = 65536;
	v->cur = v->sel0 = v->sel1 = v->clk = NOTIME;
	v->fb.asp = 2;
	argv++;
	argc--;
	optind = 1;
	while ((c = getopt_long(argc, argv, "f:k:F:g:e:c:M:p:w:r:a:b:x:y:L:l:t:n:D:dP:E:N:o:m:C:s:A:i:U:h", lo, 0)) != -1)
		switch (c) {
		case 1: case 2: case 3: out = c; break;
		case 'f': v->f = optarg; custom = 1; break;
		case 'k': v->key = optarg; custom = 1; break;
		case 'F': v->flt = optarg; break;
		case 'g': v->grp = optarg; break;
		case 'e': v->ev = optarg; break;
		case 'c': v->col = optarg; break;
		case 'M': v->cm = pick(maps, 3, optarg); break;
		case 'p': v->p = num(optarg); if (!(v->p >= 0)) usage(hview); break;
		case 'w': v->win = num(optarg); if (!(v->win >= 0)) usage(hview); break;
		case 'r': v->scale = num(optarg); if (!(v->scale >= 0)) usage(hview); break;
		case 'a': v->conf = num(optarg); if (!(v->conf > 0 && v->conf < 1)) usage(hview); break;
		case 'b': v->learn = num(optarg); break;
		case 'x': rng2(&v->ax, optarg); v->fx = 1; break;
		case 'y': rng2(&v->ay, optarg); v->fy = 1; break;
		case 'L': lg = optarg; break;
		case 'l': {
			char *q = strdup(optarg), *e = strchr(q, ',');
			if (e)
				*e++ = 0;
			v->lab[0] = *q ? q : 0;
			v->lab[1] = e;
			break;
		}
		case 't': v->title = optarg; break;
		case 'n': v->nb = (int)inum(optarg); if (v->nb < 1 || v->nb > 4096) usage(hview); break;
		case 'D': v->dist = pick(dn, 4, optarg); break;
		case 'd': v->diff = 1; break;
		case 'P': v->per = num(optarg); if (!(v->per > 0)) usage(hview); break;
		case 'E': v->eps = num(optarg); if (!(v->eps >= 0)) usage(hview); break;
		case 'N': v->max = (int)inum(optarg); if (v->max < 16 || v->max > 1 << 24) usage(hview); break;
		case 'o': if (v->nopt == LEN(v->opt)) usage(hview); v->opt[v->nopt++] = optarg; break;
		case 'm': mode = pick(mnames, 4, optarg); break;
		case 'C': depth = pick(dnames, 4, optarg); break;
		case 's': if (sscanf(optarg, "%dx%d", &cols, &rows) != 2 || cols < 1 || rows < 1) usage(hview); break;
		case 'A': v->fb.asp = num(optarg); if (!(v->fb.asp > 0.2 && v->fb.asp < 10)) usage(hview); break;
		case 'i': ms = (int)inum(optarg); if (ms < 10) usage(hview); break;
		case 'U': until = tparse(optarg); if (until == NOTIME) usage(hview); break;
		case 'h':
			printf("usage: radscope view %s [options] [spec]\n", t->name);
			vhelp(t->name);
			fputs("all options: radscope view -h\n", stdout);
			return fin();
		default: usage(hview);
		}
	if (optind < argc)
		spec = argv[optind++];
	if (optind < argc)
		usage(hview);
	if (lg) {
		v->ax.log = strchr(lg, 'x') != 0;
		v->ay.log = strchr(lg, 'y') != 0;
		if (lg[strspn(lg, "xy")] || (v->ax.log && !(t->log & LX)) || (v->ay.log && !(t->log & LY)))
			die(EUSE, "%s has no logarithmic %s axis", t->name, lg);
		if ((v->ax.log && v->fx && !(v->ax.lo > 0)) || (v->ay.log && v->fy && !(v->ay.lo > 0)))
			die(EUSE, "a logarithmic axis needs a positive range");
	}
	if (!custom) {
		v->key = t->key;
		v->f = t->f;
		v->flt = v->flt ? v->flt : t->flt;
		v->grp = v->grp ? v->grp : t->grp;
		v->ev = v->ev ? v->ev : t->ev;
	}
	if (v->scale < 0)
		v->scale = custom ? 0 : t->scale;
	if (v->p < 0)
		v->p = custom && v->scale <= 0 && (t->draw == dstrip || t->draw == dbar) ? 0 : t->p;
	if (v->win < 0)
		v->win = t->win;
	if (!(v->p > 0) && t->p > 0 && t->draw != dstrip && t->draw != dbar)
		die(EUSE, "%s needs a period", t->name);
	if (v->dist < 0)
		v->dist = v->scale > 0 ? 1 : 0;
	if (v->dist == 1 && !(v->scale > 0) && t->draw == dhist && !custom)
		v->dist = 0;
	v->win0 = v->win;
	if (v->col && v->col[0] == '#') {
		const char *q = v->col;
		for (; *q == '#' && v->ncols < NV; v->ncols++) {
			v->cols[v->ncols] = 0x1000000u | ((uint32_t)strtoul(q + 1, 0, 16) & 0xffffff);
			q += strcspn(q, ",");
			q += *q == ',';
		}
	} else
		v->vc = ex(v->col, "-c");
	v->vf = ex(v->f, "-f");
	v->vflt = ex(v->flt, "-F");
	v->vg = ex(v->grp, "-g");
	v->ve = ex(v->ev, "-e");
	v->hasg = v->vg != 0;
	v->nf = v->vf ? vmcount(v->vf) : 0;
	if (v->nf > NV)
		die(EUSE, "at most %d fields", NV);
	if (v->scale > 0 && v->nf != 2 && !t->feed)
		die(EUSE, "-r needs two fields, count and duration");
	if (!t->feed && !v->nf && t->draw != drain && t->draw != draster)
		die(EUSE, "%s needs fields: -f", t->name);
	if (t->draw == dsimp)
		optsimp(v);
	if (v->learn < 0)
		v->learn = v->scale > 0 && !v->hasg && (t->draw == dstrip || t->draw == dnum) ? 3600 : 0;
	if (v->learn > 0 && v->scale > 0)
		v->base = xalloc(sizeof *v->base);
	vreset(v);
	tty = !out && isatty(1);
	if (!out && !tty)
		die(EUSE, "standard output is not a terminal; use --dump");
	if (mode < 0)
		mode = out ? MBRAILLE : tmode();
	if (depth < 0)
		depth = out == 1 ? DMONO : out ? DTRUE : tdepth();
	v->depth = depth;
	v->ipc = out == 3;
	if (t->draw == dsimp && mode == MBRAILLE)
		mode = MQUAD;
	if (specopen(&in, spec, 0))
		die(EFAIL, "%s: %s", spec, strerror(errno));
	if (out) {
		fbinit(&v->fb, cols ? cols : 80, rows ? rows : 24, mode);
		cur = xalloc((size_t)v->fb.cols * v->fb.rows * sizeof *cur);
		prev = xalloc((size_t)v->fb.cols * v->fb.rows * sizeof *prev);
		lrinit(&l, in.fd, 0);
		while (drain_(v, &l, until, &prev, &cur, &full, out == 3, 1 << 30) == 2)
			;
		if (out < 3) {
			render(v, cur);
			if (out == 1 && mode == MASCII)
				for (i = 0; i < v->fb.cols * v->fb.rows; i++)
					cur[i].cp = asciify(cur[i].cp);
			if (out == 1)
				tdump(stdout, cur, v->fb.cols, v->fb.rows);
			else
				tframe(stdout, cur, v->fb.cols, v->fb.rows, 0, 0, v->last == NOTIME ? 0 : v->last);
		}
		specclose(&in);
		return fin();
	}
	nonblock(in.fd);
	lrinit(&l, in.fd, 1);
	i = open_tty();
	if (i < 0 || tinit(&tm, i, depth, tutf8()))
		die(EFAIL, "no terminal");
	winch = 1;
	while (!quit) {
		struct pollfd p[2];
		char ks[16];
		p[0].fd = i;
		p[0].events = POLLIN;
		p[1].fd = open ? in.fd : -1;
		p[1].events = POLLIN;
		p[1].revents = 0;
		k = ms - (int)(mono_us() / 1000 - lastdraw);
		poll(p, 2, k < 0 ? 0 : k);
		if (winch) {
			tsize(&tm);
			fbinit(&v->fb, tm.cols, tm.rows, mode);
			free(cur);
			cur = xalloc((size_t)tm.cols * tm.rows * sizeof *cur);
			lastdraw = 0;
			full = 1;
		}
		if (open && p[1].revents) {
			more = drain_(v, &l, until, &prev, &cur, &full, 0, 20000);
			open = more != 0;
			arr = mono_us() / 1000;
		}
		if (p[0].revents & POLLIN) {
			ssize_t n = read(i, ks, sizeof ks - 1);
			if (n == 1) {
				ks[1] = 0;
				if (ks[0] == 'q' || ks[0] == 3)
					break;
				if (ks[0] == ' ')
					frozen = !frozen;
				else if (ks[0] == 12) {
					free(tm.cur);
					tm.cur = 0;
				} else
					onkey(v, ks);
			}
			lastdraw = 0;
		} else if (p[0].revents & (POLLHUP | POLLERR))
			break;
		if (mono_us() / 1000 - lastdraw >= ms) {
			lastdraw = mono_us() / 1000;
			if (open && arr && v->last != NOTIME && v->live && now_ms() - v->last < 3600000)
				v->now = v->last + lastdraw - arr;
			if (t->draw == dsimp && arr && v->last != NOTIME) {
				v->now = v->last + lastdraw - arr;
				if (!psim(v->priv) && now_ms() > v->now)
					v->now = now_ms();
			}
			if (frozen && !full)
				continue;
			render(v, cur);
			tdraw(&tm, cur, tm.cols, tm.rows);
			full = 0;
		}
	}
	tfini(&tm);
	specclose(&in);
	return EOK;
}
