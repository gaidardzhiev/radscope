/*
 * Copyright (C) 2026 Ivan Gaydardzhiev
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "rs.h"

const char *verds[] = {"insufficient", "background", "elevated", "confirmed"};
const char *bstates[] = {"learning", "ok", "held", "drift"};

static double
gser(double a, double x)
{
	double s = 1 / a, t = s;
	int i;

	for (i = 1; i < 1000000; i++) {
		t *= x / (a + i);
		s += t;
		if (t < s * 1e-17)
			break;
	}
	return s * exp(-x + a * log(x) - lgamma(a));
}

static double
gcf(double a, double x)
{
	double tiny = 1e-300, b = x + 1 - a, c = 1 / tiny, d = 1 / b, h = d, an, del;
	int i;

	for (i = 1; i < 1000000; i++) {
		an = -i * (i - a);
		b += 2;
		d = an * d + b;
		if (fabs(d) < tiny)
			d = tiny;
		c = b + an / c;
		if (fabs(c) < tiny)
			c = tiny;
		d = 1 / d;
		del = d * c;
		h *= del;
		if (fabs(del - 1) < 1e-16)
			break;
	}
	return h * exp(-x + a * log(x) - lgamma(a));
}

double
gamp(double a, double x)
{
	if (!(a > 0) || !(x >= 0))
		return NAN;
	if (x == 0)
		return 0;
	return x < a + 1 ? gser(a, x) : 1 - gcf(a, x);
}

double
gamq(double a, double x)
{
	if (!(a > 0) || !(x >= 0))
		return NAN;
	if (x == 0)
		return 1;
	return x < a + 1 ? 1 - gser(a, x) : gcf(a, x);
}

static double
gsolve(double p, double q, double a)
{
	double lo = 0, hi, x, f, d, n;
	int i;

	hi = a + 10 * sqrt(a) + 10;
	while (gamq(a, hi) > q && hi < 1e300)
		hi *= 2;
	x = a > 1 ? a : hi / 2;
	for (i = 0; i < 400; i++) {
		f = p < 0.5 ? gamp(a, x) - p : q - gamq(a, x);
		if (f > 0)
			hi = x;
		else
			lo = x;
		if (f == 0 || hi - lo <= 4e-16 * hi)
			break;
		d = exp(-x + (a - 1) * log(x) - lgamma(a));
		n = d > 0 ? x - f / d : -1;
		if (!(n > lo && n < hi))
			n = (lo + hi) / 2;
		if (n == x)
			break;
		x = n;
	}
	return x;
}

double
gaminv(double p, double a)
{
	if (!(a > 0) || !(p >= 0 && p <= 1))
		return NAN;
	if (p == 0)
		return 0;
	if (p == 1)
		return INFINITY;
	return gsolve(p, 1 - p, a);
}

double
chi2q(double p, double df)
{
	return 2 * gaminv(p, df / 2);
}

double
normsf(double z)
{
	return 0.5 * erfc(z / 1.4142135623730950488);
}

double
normq(double p)
{
	double lo = -40, hi = 40, m;
	int i;

	if (!(p > 0 && p < 1))
		return p == 0 ? -INFINITY : p == 1 ? INFINITY : NAN;
	for (i = 0; i < 200 && hi - lo > 1e-15 * (1 + fabs(lo)); i++) {
		m = (lo + hi) / 2;
		if (p < 0.5 ? normsf(-m) < p : normsf(m) > 1 - p)
			lo = m;
		else
			hi = m;
	}
	return (lo + hi) / 2;
}

static double
bcf(double a, double b, double x)
{
	double tiny = 1e-300, c = 1, d, h, aa, del;
	int m;

	d = 1 - (a + b) * x / (a + 1);
	if (fabs(d) < tiny)
		d = tiny;
	d = 1 / d;
	h = d;
	for (m = 1; m < 1000000; m++) {
		aa = m * (b - m) * x / ((a + 2 * m - 1) * (a + 2 * m));
		d = 1 + aa * d;
		if (fabs(d) < tiny)
			d = tiny;
		c = 1 + aa / c;
		if (fabs(c) < tiny)
			c = tiny;
		d = 1 / d;
		h *= d * c;
		aa = -(a + m) * (a + b + m) * x / ((a + 2 * m) * (a + 2 * m + 1));
		d = 1 + aa * d;
		if (fabs(d) < tiny)
			d = tiny;
		c = 1 + aa / c;
		if (fabs(c) < tiny)
			c = tiny;
		d = 1 / d;
		del = d * c;
		h *= del;
		if (fabs(del - 1) < 1e-16)
			break;
	}
	return h;
}

double
betai(double a, double b, double x)
{
	double f;

	if (!(a > 0) || !(b > 0) || !(x >= 0 && x <= 1))
		return NAN;
	if (x == 0 || x == 1)
		return x;
	f = exp(lgamma(a + b) - lgamma(a) - lgamma(b) + a * log(x) + b * log1p(-x));
	if (x < (a + 1) / (a + b + 2))
		return f * bcf(a, b, x) / a;
	return 1 - f * bcf(b, a, 1 - x) / b;
}

double
ppmf(double k, double mu)
{
	if (!(mu >= 0) || isnan(k))
		return NAN;
	if (k < 0 || k != floor(k))
		return 0;
	if (mu == 0)
		return k == 0;
	return exp(k * log(mu) - mu - lgamma(k + 1));
}

double
pcdf(double k, double mu)
{
	if (!(mu >= 0) || isnan(k))
		return NAN;
	k = floor(k);
	if (k < 0)
		return 0;
	return mu == 0 ? 1 : gamq(k + 1, mu);
}

double
pquant(double p, double mu)
{
	double lo = -1, hi = mu + 10 * sqrt(mu) + 10, m;

	if (!(mu >= 0) || !(p >= 0 && p < 1))
		return NAN;
	while (pcdf(hi, mu) < p)
		hi *= 2;
	hi = floor(hi);
	while (hi - lo > 1) {
		m = floor((lo + hi) / 2);
		if (pcdf(m, mu) >= p)
			hi = m;
		else
			lo = m;
	}
	return hi;
}

double
plo(double n, double c)
{
	if (!(n >= 0) || !(c > 0 && c < 1))
		return NAN;
	return n == 0 ? 0 : gsolve((1 - c) / 2, 1 - (1 - c) / 2, n);
}

double
phi(double n, double c)
{
	if (!(n >= 0) || !(c > 0 && c < 1))
		return NAN;
	return gsolve(1 - (1 - c) / 2, (1 - c) / 2, n + 1);
}

double
pratio(double n, double t, double n0, double t0)
{
	if (!(n >= 0) || !(n0 >= 0) || !(t > 0) || !(t0 > 0))
		return NAN;
	return n == 0 ? 1 : betai(n, n0 + 1, t / (t + t0));
}

double
crit(double n0, double t0, double t, double a)
{
	double r = n0 / t0;

	if (!(n0 >= 0) || !(t0 > 0) || !(t > 0) || !(a > 0 && a < 1))
		return NAN;
	return -normq(a) * sqrt(r / t + r / t0);
}

double
dlim(double n0, double t0, double t, double a, double b)
{
	double ys = crit(n0, t0, t, a), k, r = n0 / t0, s;

	if (isnan(ys) || !(b > 0 && b < 1))
		return NAN;
	k = -normq(b);
	s = r / t + r / t0;
	if (k <= 0)
		return ys;
	return ys + (k * k / t + sqrt(k * k * k * k / (t * t) + 4 * k * k * (ys / t + s))) / 2;
}

double
dtcorr(double r, double tau, int par)
{
	double x;
	int i;

	if (!(r >= 0) || !(tau >= 0))
		return NAN;
	if (!par)
		return r * tau < 1 ? r / (1 - r * tau) : NAN;
	if (r * tau > exp(-1.0))
		return NAN;
	for (x = r, i = 0; i < 10000; i++) {
		double y = r * exp(x * tau);
		if (fabs(y - x) <= 1e-14 * y)
			return y;
		x = y;
	}
	return x;
}

int
verdict(double n, double us, double n0, double us0, double alpha)
{
	if (!(n >= 0) || !(n0 > 0) || !(us > 0) || !(us0 > 0))
		return VINS;
	if (pratio(n, us, n0, us0) < alpha)
		return VEL;
	return dlim(n0, us0 / 1e6, us / 1e6, alpha, 0.05) <= n0 / us0 * 1e6 ? VBG : VINS;
}

static int
dcmp(const void *a, const void *b)
{
	double x = *(const double *)a, y = *(const double *)b;

	return (x > y) - (x < y);
}

double
ksexp(const double *x, int n)
{
	double *v, m = 0, d = 0, f;
	int i;

	if (n < 1)
		return NAN;
	v = xalloc(n * sizeof *v);
	for (i = 0; i < n; i++)
		m += v[i] = x[i];
	m /= n;
	qsort(v, n, sizeof *v, dcmp);
	for (i = 0; i < n; i++) {
		f = -expm1(-v[i] / m);
		if ((i + 1.0) / n - f > d)
			d = (i + 1.0) / n - f;
		if (f - (double)i / n > d)
			d = f - (double)i / n;
	}
	free(v);
	return d * sqrt(n);
}

void
baseinit(struct base *b, double blk, double learn, double win, double alpha)
{
	memset(b, 0, sizeof *b);
	if (win < learn)
		win = learn;
	if (win / blk > BBLK)
		blk = win / BBLK;
	b->blkus = llround(blk * 1e6);
	b->learnus = llround(learn * 1e6);
	b->nblk = (int)ceil(win / blk - 1e-9);
	if (b->nblk < 1)
		b->nblk = 1;
	if (b->nblk > BBLK)
		b->nblk = BBLK;
	b->alpha = alpha;
}

static double
twosided(double n, double us, double n0, double us0)
{
	double a = pratio(n, us, n0, us0), b = pratio(n0, us0, n, us);

	a = 2 * (a < b ? a : b);
	return a < 1 ? a : 1;
}

static void
baselearn(struct base *b)
{
	double v[BBLK], r;
	int i, it, keep[BBLK], k;
	int64_t n, us, pn = -1;

	for (i = 0; i < b->cnt; i++)
		v[i] = (double)b->bn[i] / b->bus[i];
	qsort(v, b->cnt, sizeof *v, dcmp);
	r = b->cnt % 2 ? v[b->cnt / 2] : (v[b->cnt / 2 - 1] + v[b->cnt / 2]) / 2;
	n = us = 0;
	for (it = 0; it < 20; it++) {
		for (i = 0, n = us = 0; i < b->cnt; i++) {
			double mu = r * b->bus[i], lo = pcdf(b->bn[i], mu), hi = b->bn[i] ? gamp(b->bn[i], mu) : 1;
			keep[i] = 2 * (lo < hi ? lo : hi) >= b->alpha;
			if (keep[i]) {
				n += b->bn[i];
				us += b->bus[i];
			}
		}
		if (!us || n == pn)
			break;
		pn = n;
		r = (double)n / us;
	}
	for (i = k = 0; i < b->cnt; i++)
		if (keep[i]) {
			b->bn[k] = b->bn[i];
			b->bus[k++] = b->bus[i];
		} else {
			b->rejn += b->bn[i];
			b->rejus += b->bus[i];
		}
	b->cnt = k;
	b->head = k % b->nblk;
	b->wn = n;
	b->wus = us;
	if (us < b->learnus / 2)
		return;
	b->an = b->n = n;
	b->aus = b->us = us;
	b->st = BLOK;
}

static void
baseadd(struct base *b, int64_t n, int64_t us)
{
	if (b->cnt == b->nblk) {
		b->wn -= b->bn[b->head];
		b->wus -= b->bus[b->head];
	} else
		b->cnt++;
	b->bn[b->head] = n;
	b->bus[b->head] = us;
	b->head = (b->head + 1) % b->nblk;
	b->wn += n;
	b->wus += us;
}

void
basefeed(struct base *b, int64_t n, int64_t us)
{
	int64_t sn = 0, su = 0;
	int i;

	if (us <= 0 || n < 0)
		return;
	b->cn += n;
	b->cus += us;
	if (b->cus < b->blkus)
		return;
	n = b->cn;
	us = b->cus;
	b->cn = b->cus = 0;
	if (b->st == BLEARN) {
		baseadd(b, n, us);
		if (b->wus >= b->learnus || b->cnt == b->nblk)
			baselearn(b);
		return;
	}
	if (twosided(n, us, b->n, b->us) < b->alpha) {
		b->rejn += n;
		b->rejus += us;
		if (++b->run >= 3 && b->st == BLOK)
			b->st = BHELD;
	} else {
		b->run = 0;
		b->gn[b->gc] = n;
		b->gus[b->gc++] = us;
	}
	if (++b->gk < 10)
		return;
	for (i = 0; i < b->gc; i++) {
		sn += b->gn[i];
		su += b->gus[i];
	}
	if (b->gc < 5 || twosided(sn, su, b->n, b->us) < b->alpha) {
		b->rejn += sn;
		b->rejus += su;
		b->gc = b->gk = 0;
		if (b->st == BLOK)
			b->st = BHELD;
		return;
	}
	for (i = 0; i < b->gc; i++)
		baseadd(b, b->gn[i], b->gus[i]);
	b->gc = b->gk = 0;
	if (twosided(b->wn, b->wus, b->an, b->aus) < 1e-6) {
		b->st = BDRIFT;
		b->n = b->an;
		b->us = b->aus;
	} else {
		b->st = BLOK;
		b->n = b->wn;
		b->us = b->wus;
	}
}

double
baserate(const struct base *b)
{
	return b->st == BLEARN || b->us <= 0 ? NAN : b->n * 1e6 / b->us;
}

void
seqinit(struct seq *q, double r0, double ratio, double lo, double h)
{
	memset(q, 0, sizeof *q);
	q->r0 = r0;
	q->ratio = ratio;
	q->lr = log(ratio);
	q->lo = lo;
	q->h = h;
}

int
seqfeed(struct seq *q, int64_t n, int64_t us)
{
	q->s += n * q->lr - q->r0 * (q->ratio - 1) * us / 1e6;
	q->last = q->s;
	q->n += n;
	q->us += us;
	if (q->s >= q->h) {
		q->s = 0;
		return 1;
	}
	if (q->s <= q->lo)
		q->s = 0;
	return 0;
}

struct chain {
	double *x, *p, mu, lr, drift, lo, h, w;
	int n, z, i0, kmax, merge;
};

static void
chinit(struct chain *c, double mu, double lr, double drift, double lo, double h)
{
	double w, g = h - lo;
	int i, i1;

	memset(c, 0, sizeof *c);
	c->merge = 1;
	while (drift * c->merge < g / 1500 && c->merge < 1 << 20)
		c->merge *= 2;
	mu *= c->merge;
	drift *= c->merge;
	w = lr * (mu > 1 ? sqrt(mu) : 1) / 20;
	if (w > g / 300)
		w = g / 300;
	if (w < g / 3000)
		w = g / 3000;
	if (drift < g)
		w = drift / ceil(drift / w);
	c->mu = mu;
	c->lr = lr;
	c->drift = drift;
	c->lo = lo;
	c->h = h;
	c->w = w;
	c->i0 = (int)floor(lo / w) + 1;
	i1 = (int)ceil(h / w) - 1;
	if (lo == 0)
		c->i0 = 1;
	c->x = xalloc((i1 - c->i0 + 3) * sizeof *c->x);
	c->x[c->n++] = lo;
	for (i = c->i0; i <= i1; i++)
		c->x[c->n++] = i * w;
	c->x[c->n++] = h;
	c->z = lo == 0 ? 0 : 1 - c->i0;
	c->kmax = (int)pquant(1 - 1e-13, mu) + 1;
	c->p = xalloc((c->kmax + 1) * sizeof *c->p);
	for (i = 0; i <= c->kmax; i++)
		c->p[i] = ppmf(i, mu);
}

static int
chto(const struct chain *c, double y, double *f)
{
	int i;

	*f = 0;
	if (y >= c->h)
		return -1;
	if (y <= c->lo)
		return c->z;
	i = (int)floor(y / c->w) - c->i0 + 1;
	i = i < 0 ? 0 : i > c->n - 2 ? c->n - 2 : i;
	*f = (y - c->x[i]) / (c->x[i + 1] - c->x[i]);
	*f = *f < 1e-9 ? 0 : *f > 1 ? 1 : *f;
	return i;
}

static void
chfree(struct chain *c)
{
	free(c->x);
	free(c->p);
}

double
seqarl(double mu, double lr, double drift, double lo, double h)
{
	struct chain c;
	double *a, *t, *q, *r, f, g, v;
	int b, i, j, k, m, *mn;

	chinit(&c, mu, lr, drift, lo, h);
	b = c.drift < h - lo ? (int)ceil(c.drift / c.w) + 2 : c.n;
	b = b > c.n ? c.n : b;
	a = xalloc((size_t)c.n * b * sizeof *a);
	q = xalloc(c.n * sizeof *q);
	r = xalloc(c.n * sizeof *r);
	mn = xalloc(c.n * sizeof *mn);
	t = xalloc((c.n + 1) * sizeof *t);
	for (i = c.n - 1; i >= 0; i--) {
		memset(t, 0, (c.n + 1) * sizeof *t);
		t[i] = 1;
		v = 1;
		for (k = 0; k <= c.kmax; k++) {
			j = chto(&c, c.x[i] + k * lr - c.drift, &f);
			if (j < 0)
				break;
			t[j] -= c.p[k] * (1 - f);
			t[j + 1] -= c.p[k] * f;
		}
		for (j = c.n - 1; j > i; j--) {
			if (t[j] == 0)
				continue;
			g = t[j];
			t[j] = 0;
			for (m = mn[j]; m < j; m++)
				t[m] -= g * a[(size_t)j * b + j - m];
			if (c.z < mn[j])
				t[c.z] -= g * q[j];
			v -= g * r[j];
		}
		mn[i] = i - b + 1 < 0 ? 0 : i - b + 1;
		for (m = mn[i]; m < i; m++)
			a[(size_t)i * b + i - m] = t[m] / t[i];
		q[i] = c.z < mn[i] ? t[c.z] / t[i] : 0;
		r[i] = v / t[i];
	}
	for (i = 0; i <= c.z; i++)
		for (m = mn[i]; m < i; m++)
			r[i] -= a[(size_t)i * b + i - m] * r[m];
	v = r[c.z] * c.merge;
	free(a);
	free(q);
	free(r);
	free(mn);
	free(t);
	chfree(&c);
	return v;
}

double
seqpdet(double mu, double lr, double drift, double lo, double h, int steps)
{
	struct chain c;
	double *u, *v, *t, f, det = 0, rest;
	int i, j, k, s;

	chinit(&c, mu, lr, drift, lo, h);
	u = xalloc((c.n + 1) * sizeof *u);
	v = xalloc((c.n + 1) * sizeof *v);
	memset(u, 0, (c.n + 1) * sizeof *u);
	u[c.z] = 1;
	for (s = 0; s < steps / c.merge; s++) {
		memset(v, 0, (c.n + 1) * sizeof *v);
		for (i = 0; i < c.n; i++) {
			if (u[i] == 0)
				continue;
			rest = 1;
			for (k = 0; k <= c.kmax; k++) {
				j = chto(&c, c.x[i] + k * lr - c.drift, &f);
				if (j < 0)
					break;
				v[j] += u[i] * c.p[k] * (1 - f);
				v[j + 1] += u[i] * c.p[k] * f;
				rest -= c.p[k];
			}
			if (k <= c.kmax)
				det += u[i] * rest;
		}
		t = u;
		u = v;
		v = t;
	}
	free(u);
	free(v);
	chfree(&c);
	return det;
}

double
seqh(double r0, double ratio, double dt, double lo, double farday)
{
	double mu = r0 * dt, lr = log(ratio), dr = mu * (ratio - 1);
	double want, a, b, fa, fb, c, fc;
	int i;

	if (!(r0 > 0) || !(ratio > 1) || !(dt > 0) || !(farday > 0) || !(mu < 1e5))
		return NAN;
	want = log(86400 / (farday * dt));
	a = 0.5;
	fa = log(seqarl(mu, lr, dr, lo, a)) - want;
	if (fa > 0)
		return a;
	for (b = 2; b < 200; b *= 1.6) {
		fb = log(seqarl(mu, lr, dr, lo, b)) - want;
		if (fb > 0 || isnan(fb))
			break;
		a = b;
		fa = fb;
	}
	for (i = 0; i < 7; i++) {
		c = a - fa * (b - a) / (fb - fa);
		if (!(c > a && c < b) || i % 3 == 2)
			c = (a + b) / 2;
		fc = log(seqarl(mu, lr, dr, lo, c)) - want;
		if (fabs(fc) < 0.004)
			return c;
		if (fc > 0) {
			b = c;
			fb = fc;
		} else {
			a = c;
			fa = fc;
		}
	}
	return b;
}

static void
bgarg(const char *s, double *n0, double *us0)
{
	char *e;

	*n0 = strtod(s, &e);
	if (*e != ':' || !(*n0 >= 0))
		die(EUSE, "background must be counts:seconds");
	*us0 = num(e + 1) * 1e6;
	if (!(*us0 > 0))
		die(EUSE, "background must be counts:seconds");
}

struct stat_ {
	double w, conf, alpha, tau, n0, us0, sens;
	int par, taudev, dead, fixed, all;
	char src[64];
	int64_t n, us, end, wms;
	int any;
	struct base b;
};

static void
statout(struct stat_ *s, int64_t t)
{
	double lo, hi, r, bn, bus, c[3];
	int v;
	char m[32];

	if (!s->any || s->us <= 0)
		return;
	bn = s->fixed ? s->n0 : s->b.n;
	bus = s->fixed ? s->us0 : s->b.us;
	r = s->n * 6e7 / s->us;
	lo = plo(s->n, s->conf) * 6e7 / s->us;
	hi = phi(s->n, s->conf) * 6e7 / s->us;
	v = verdict(s->n, s->us, bn, bus, s->alpha);
	put(t, "stat", "stat", "%lld\t%lld\t%.3f\t%.3f\t%.3f\t%g\t%s\tdpc:%s%s%s", (long long)s->n, (long long)s->us, r, lo, hi, s->conf, verds[v], s->src, bus > 0 && !s->fixed ? ",base:" : "", bus > 0 && !s->fixed ? "stat" : "");
	if (s->dead) {
		c[0] = dtcorr(r / 60, s->tau, s->par) * 60;
		c[1] = dtcorr(lo / 60, s->tau, s->par) * 60;
		c[2] = dtcorr(hi / 60, s->tau, s->par) * 60;
		snprintf(m, sizeof m, "%s%s", s->par ? "paralyzable" : "nonparalyzable", s->taudev ? "(bound)" : "");
		if (s->tau >= 0 && !isnan(c[0]) && !isnan(c[2]))
			put(t, "stat", "sdt", "%lld\t%lld\t%.3f\t%.3f\t%.3f\t%.1f\t%s\tstat:stat", (long long)s->n, (long long)s->us, c[0], c[1], c[2], s->tau * 1e6, m);
		else
			put(t, "stat", "sdt", "%lld\t%lld\t-\t-\t-\t-\tunavailable\tstat:stat", (long long)s->n, (long long)s->us);
	}
	if (s->sens > 0)
		put(t, "stat", "dose", "%.4f\t%.4f\t%.4f\t%.3f\testimate\tstat:stat,cfg:%s", r / s->sens, lo / s->sens, hi / s->sens, s->sens, s->src);
	else
		put(t, "stat", "dose", "-\t-\t-\t-\tunavailable\tstat:stat");
	if (s->fixed)
		put(t, "stat", "base", "%.0f\t%.0f\t%.3f\t%.3f\t%.3f\tok\tgiven", bn, bus, bn * 6e7 / bus, plo(bn, s->conf) * 6e7 / bus, phi(bn, s->conf) * 6e7 / bus);
	else if (s->b.st == BLEARN)
		put(t, "stat", "base", "%lld\t%lld\t-\t-\t-\tlearning\tdpc:%s", (long long)(s->b.wn + s->b.cn), (long long)(s->b.wus + s->b.cus), s->src);
	else
		put(t, "stat", "base", "%lld\t%lld\t%.3f\t%.3f\t%.3f\t%s\tdpc:%s", (long long)s->b.n, (long long)s->b.us, bn * 6e7 / bus, plo(bn, s->conf) * 6e7 / bus, phi(bn, s->conf) * 6e7 / bus, bstates[s->b.st], s->src);
	s->n = s->us = 0;
	s->any = 0;
}

static const char hstat[] =
	"usage: radscope stat [options] < stream\n"
	"pool pulses and time in consecutive windows and write for each: stat (rate with\n"
	"exact Poisson interval and verdict), dose, base and, with -d, sdt records\n"
	"  -w secs     window, default 60\n"
	"  -c conf     confidence level, default 0.95\n"
	"  -a alpha    error probability of `elevated', default 0.001\n"
	"  -n source   use dpc records of this source; default the first one seen\n"
	"  -b n:secs   background known from a separate measurement\n"
	"  -L secs     learn the background from this much data, default 3600\n"
	"  -W secs     then track it over this window, default 86400\n"
	"  -d us[,p]   dead-time correction as a separate record; ,p paralyzable\n"
	"  -d dev      use the bound reported by the device\n"
	"  -A          copy the input records too\n";

int
cstat(int argc, char **argv)
{
	static struct stat_ s;
	static struct lr l;
	static struct rec r;
	int c;
	double L = 3600, W = 86400;
	int64_t n, us, t = 0;
	char *e;

	if (cmdhelp(argc, argv, hstat))
		return EOK;
	s.w = 60;
	s.conf = 0.95;
	s.alpha = 0.001;
	while ((c = getopt(argc, argv, "w:c:a:n:b:L:W:d:Ah")) != -1)
		switch (c) {
		case 'w': s.w = num(optarg); break;
		case 'c': s.conf = num(optarg); break;
		case 'a': s.alpha = num(optarg); break;
		case 'n': scpy(s.src, optarg, sizeof s.src); break;
		case 'b': bgarg(optarg, &s.n0, &s.us0); s.fixed = 1; break;
		case 'L': L = num(optarg); break;
		case 'W': W = num(optarg); break;
		case 'd':
			s.dead = 1;
			if (!strcmp(optarg, "dev")) {
				s.taudev = 1;
				s.tau = -1;
				break;
			}
			s.tau = strtod(optarg, &e) / 1e6;
			s.par = !strcmp(e, ",p");
			if (*e && !s.par)
				usage(hstat);
			break;
		case 'A': s.all = 1; break;
		default: usage(hstat);
		}
	if (optind < argc || s.w < 0.001 || !(s.conf > 0 && s.conf < 1) || !(s.alpha > 0 && s.alpha < 1) || L <= 0)
		usage(hstat);
	s.wms = llround(s.w * 1000);
	s.end = NOTIME;
	baseinit(&s.b, 60, L, W, 0.001);
	lrinit(&l, 0, 0);
	while (rnext(&l, &r) > 0) {
		t = r.t;
		if (s.end == NOTIME)
			s.end = (t >= 0 ? t / s.wms : -((-t + s.wms - 1) / s.wms)) * s.wms + s.wms;
		if (t >= s.end) {
			statout(&s, s.end);
			s.end += (t - s.end) / s.wms * s.wms + s.wms;
		}
		if (s.all)
			rput(stdout, &r);
		if (riskey(&r, "cfg") && r.nf > 4 && (!s.src[0] || !strcmp(r.f[1], s.src))) {
			if (!strcmp(r.f[3], "tubeSensitivity"))
				s.sens = fnum(r.f[4]);
			if (s.taudev && !strcmp(r.f[3], "tubeDeadTime"))
				s.tau = isnan(fnum(r.f[4])) ? -1 : fnum(r.f[4]);
		}
		if (!riskey(&r, "dpc"))
			continue;
		if (!s.src[0])
			scpy(s.src, r.f[1], sizeof s.src);
		if (strcmp(s.src, r.f[1]))
			continue;
		n = rint64(&r, "n");
		us = rint64(&r, "us");
		if (n < 0 || us <= 0)
			continue;
		s.n += n;
		s.us += us;
		s.any = 1;
		basefeed(&s.b, n, us);
	}
	statout(&s, t);
	return fin();
}

static const char hdetect[] =
	"usage: radscope detect [options] < stream\n"
	"       radscope detect -K alarms -r cps [options]\n"
	"sequential detectors for an increase over the baseline; writes det records with\n"
	"st `armed' when a threshold is (re)computed and `alarm' when it is crossed\n"
	"  -k kind     cusum, sprt or both (default)\n"
	"  -R ratio    increase to detect, relative to the baseline, default 2\n"
	"  -F far      false alarms per day of each detector, default 0.1\n"
	"  -B beta     SPRT: probability of missing that increase in one test, default 0.05\n"
	"  -i secs     nominal interval of the dpc records; default from the first one\n"
	"  -b n:secs, -L secs, -W secs, -n source   as for stat\n"
	"  -v          write the statistic for every record\n"
	"  -A          copy the input records too\n"
	"calibration: simulate with a known rate and measure the real false alarm rate\n"
	"  -K alarms   collect this many false alarms\n"
	"  -r cps      true rate in counts per second\n"
	"  -S seed     default 1; use different seeds for calibration and validation\n"
	"  -T secs     also the probability of detection within this time (default 300)\n";

static const char *dk[] = {"cusum", "sprt"};

static int
dcalib(double r0, double ratio, double dt, double beta, double far, long want, uint64_t seed, int kinds, double T)
{
	struct rng g;
	struct seq q;
	int k, rc = EOK, st;
	double lo, h, arl, a1, days, m, fl, fh, del, pd, sd;
	long al, i, hit, runs, steps;
	int64_t us = llround(dt * 1e6), tot;

	for (k = 0; k < 2; k++) {
		if (!(kinds & (1 << k)))
			continue;
		lo = k ? log(beta) : 0;
		h = seqh(r0, ratio, dt, lo, far);
		arl = seqarl(r0 * dt, log(ratio), r0 * dt * (ratio - 1), lo, h);
		a1 = seqarl(r0 * ratio * dt, log(ratio), r0 * dt * (ratio - 1), lo, h);
		rseed(&g, seed * 2 + k);
		seqinit(&q, r0, ratio, lo, h);
		for (al = 0, tot = 0; al < want && tot < 4000000000LL; tot++)
			al += seqfeed(&q, rpois(&g, r0 * dt), us);
		days = tot * dt / 86400;
		m = al / days;
		fl = plo(al, 0.95) / days;
		fh = phi(al, 0.95) / days;
		runs = 20000;
		steps = (long)(T / dt + 0.5);
		for (i = hit = 0, del = sd = 0; i < runs; i++) {
			seqinit(&q, r0, ratio, lo, h);
			for (st = 1; !seqfeed(&q, rpois(&g, r0 * ratio * dt), us); st++)
				;
			del += st;
			sd += (double)st * st;
			hit += st <= steps;
		}
		del /= runs;
		pd = seqpdet(r0 * ratio * dt, log(ratio), r0 * dt * (ratio - 1), lo, h, steps);
		printf("detector\t%s\n", dk[k]);
		printf("rate_cps\t%g\nratio\t%g\ninterval_s\t%g\nseed\t%llu\n", r0, ratio, dt, (unsigned long long)seed);
		printf("threshold\t%.6f\n", h);
		printf("far_configured_per_day\t%g\n", far);
		printf("far_computed_per_day\t%.6g\n", 86400 / (arl * dt));
		printf("far_measured_per_day\t%.6g\t%.6g\t%.6g\n", m, fl, fh);
		printf("false_alarms\t%ld\nsimulated_days\t%.6g\nsimulated_pulses\t%lld\n", al, days, (long long)q.n + (long long)(tot * r0 * dt));
		printf("arl0_computed_s\t%.6g\narl0_measured_s\t%.6g\n", arl * dt, al ? tot * dt / al : NAN);
		printf("delay_computed_s\t%.6g\ndelay_measured_s\t%.6g\t%.3g\n", a1 * dt, del * dt, sqrt((sd / runs - del * del) / runs) * dt);
		printf("pdet_within_s\t%g\npdet_computed\t%.5f\npdet_measured\t%.5f\n", T, pd, (double)hit / runs);
		st = al > 0 && m / far >= acc("far_lo") && m / far <= acc("far_hi") &&
			fabs(del / a1 - 1) <= acc("delay_rel") && fabs((double)hit / runs - pd) <= acc("pdet_abs");
		printf("result\t%s\n", st ? "PASS" : "FAIL");
		if (!st)
			rc = ETEST;
	}
	return fin() ? EFAIL : rc;
}

int
cdetect(int argc, char **argv)
{
	static struct base b;
	static struct lr l;
	static struct rec r;
	struct seq q[2];
	int c, kinds = 3, k, armed = 0, fixed = 0, verb = 0, all = 0;
	double ratio = 2, far = 0.1, beta = 0.05, dt = 0, n0 = 0, us0 = 0, L = 3600, W = 86400, rate = 0, r0, hr = 0, T = 300;
	long cal = 0;
	uint64_t seed = 1;
	char src[64] = "";
	int64_t n, us;

	if (cmdhelp(argc, argv, hdetect))
		return EOK;
	while ((c = getopt(argc, argv, "k:R:F:B:i:b:L:W:n:vAK:r:S:T:h")) != -1)
		switch (c) {
		case 'k':
			kinds = !strcmp(optarg, "cusum") ? 1 : !strcmp(optarg, "sprt") ? 2 : !strcmp(optarg, "both") ? 3 : 0;
			break;
		case 'R': ratio = num(optarg); break;
		case 'F': far = num(optarg); break;
		case 'B': beta = num(optarg); break;
		case 'i': dt = num(optarg); break;
		case 'b': bgarg(optarg, &n0, &us0); fixed = 1; break;
		case 'L': L = num(optarg); break;
		case 'W': W = num(optarg); break;
		case 'n': scpy(src, optarg, sizeof src); break;
		case 'v': verb = 1; break;
		case 'A': all = 1; break;
		case 'K': cal = (long)inum(optarg); break;
		case 'r': rate = num(optarg); break;
		case 'S': seed = (uint64_t)inum(optarg); break;
		case 'T': T = num(optarg); break;
		default: usage(hdetect);
		}
	if (optind < argc || !kinds || ratio <= 1 || far <= 0 || !(beta > 0 && beta < 1) || L <= 0)
		usage(hdetect);
	if (cal) {
		if (rate <= 0)
			usage(hdetect);
		return dcalib(rate, ratio, dt > 0 ? dt : 1, beta, far, cal, seed, kinds, T);
	}
	baseinit(&b, 60, L, W, 0.001);
	memset(q, 0, sizeof q);
	lrinit(&l, 0, 0);
	while (rnext(&l, &r) > 0) {
		if (all)
			rput(stdout, &r);
		if (!riskey(&r, "dpc"))
			continue;
		if (!src[0])
			scpy(src, r.f[1], sizeof src);
		n = rint64(&r, "n");
		us = rint64(&r, "us");
		if (strcmp(src, r.f[1]) || n < 0 || us <= 0)
			continue;
		if (dt <= 0)
			dt = us / 1e6;
		r0 = fixed ? n0 * 1e6 / us0 : baserate(&b);
		if (r0 > 0) {
			if (!armed || fabs(r0 / hr - 1) > 0.05) {
				hr = r0;
				for (k = 0; k < 2; k++) {
					double lo = k ? log(beta) : 0, h, s = q[k].s;
					if (!(kinds & (1 << k)))
						continue;
					h = seqh(r0, ratio, dt, lo, far);
					seqinit(&q[k], r0, ratio, lo, h);
					q[k].s = armed ? s : 0;
					put(r.t, "detect", "det", "%s\t%.4f\t%.4f\t%.6f\t%g\tarmed\tdpc:%s", dk[k], q[k].s, h, r0, ratio, src);
				}
				armed = 1;
			}
			for (k = 0; k < 2; k++) {
				int a;
				if (!(kinds & (1 << k)))
					continue;
				q[k].r0 = r0;
				a = seqfeed(&q[k], n, us);
				if (a || verb)
					put(r.t, "detect", "det", "%s\t%.4f\t%.4f\t%.6f\t%g\t%s\tdpc:%s", dk[k], q[k].last, q[k].h, r0, ratio, a ? "alarm" : "ok", src);
			}
		}
		basefeed(&b, n, us);
	}
	return fin();
}

static const char hcalc[] =
	"usage: radscope calc <function> <arguments>\n"
	"evaluate one function of the statistics engine\n"
	"  ppmf k mu | pcdf k mu | pquant p mu | plo n conf | phi n conf\n"
	"  gamp a x | gamq a x | gaminv p a | chi2q p df | normq p | betai a b x\n"
	"  pratio n t n0 t0 | crit n0 t0 t alpha | dlim n0 t0 t alpha beta\n"
	"  dtcorr cps tau_s paralyzable(0|1)\n"
	"  cusumh r0 ratio dt far | sprth r0 ratio dt far beta\n"
	"  verdict n us n0 us0 alpha | cover mu conf (exact coverage of the interval)\n"
	"  gdist lat1 lon1 lat2 lon2 | cellrow lat size | cellcol lat lon size\n"
	"  celllat row size | celllon row col size\n";

double
calcfn(const char *f, const double *a, int n, int *ok)
{
	int64_t row, col;
	double s = 0, k;

	*ok = 1;
#define F(name, cnt, e) if (n == cnt && !strcmp(f, name)) return (e)
	F("ppmf", 2, ppmf(a[0], a[1]));
	F("pcdf", 2, pcdf(a[0], a[1]));
	F("pquant", 2, pquant(a[0], a[1]));
	F("plo", 2, plo(a[0], a[1]));
	F("phi", 2, phi(a[0], a[1]));
	F("gamp", 2, gamp(a[0], a[1]));
	F("gamq", 2, gamq(a[0], a[1]));
	F("gaminv", 2, gaminv(a[0], a[1]));
	F("chi2q", 2, chi2q(a[0], a[1]));
	F("normq", 1, normq(a[0]));
	F("betai", 3, betai(a[0], a[1], a[2]));
	F("pratio", 4, pratio(a[0], a[1], a[2], a[3]));
	F("crit", 4, crit(a[0], a[1], a[2], a[3]));
	F("dlim", 5, dlim(a[0], a[1], a[2], a[3], a[4]));
	F("dtcorr", 3, dtcorr(a[0], a[1], a[2] != 0));
	F("cusumh", 4, seqh(a[0], a[1], a[2], 0, a[3]));
	F("sprth", 5, seqh(a[0], a[1], a[2], log(a[4]), a[3]));
	F("gdist", 4, gdist(a[0], a[1], a[2], a[3]));
	F("celllat", 2, celllat((int64_t)a[0], a[1]));
	F("celllon", 3, celllon((int64_t)a[0], (int64_t)a[1], a[2]));
	if (n == 2 && !strcmp(f, "cellrow")) {
		cellof(a[0], 0, a[1], &row, &col);
		return row;
	}
	if (n == 3 && !strcmp(f, "cellcol")) {
		cellof(a[0], a[1], a[2], &row, &col);
		return col;
	}
	if (n == 2 && !strcmp(f, "cover")) {
		for (k = 0; k < a[0] + 20 * sqrt(a[0]) + 50; k++)
			if (plo(k, a[1]) <= a[0] && a[0] <= phi(k, a[1]))
				s += ppmf(k, a[0]);
		return s;
	}
#undef F
	*ok = 0;
	return NAN;
}

int
ccalc(int argc, char **argv)
{
	double a[8], v;
	int i, n, ok;

	if (cmdhelp(argc, argv, hcalc))
		return EOK;
	n = argc - 2;
	if (n < 1 || n > 8)
		usage(hcalc);
	for (i = 0; i < n; i++)
		a[i] = num(argv[i + 2]);
	if (n == 5 && !strcmp(argv[1], "verdict")) {
		puts(verds[verdict(a[0], a[1], a[2], a[3], a[4])]);
		return fin();
	}
	v = calcfn(argv[1], a, n, &ok);
	if (!ok)
		usage(hcalc);
	printf("%.12g\n", v);
	return fin();
}
