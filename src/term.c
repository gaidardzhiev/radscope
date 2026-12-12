/*
 * Copyright (C) 2026 Ivan Gaydardzhiev
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "term.h"
#include <sys/ioctl.h>
#include <termios.h>
#include <time.h>

volatile sig_atomic_t winch;
const char *mnames[] = {"ascii", "half", "quad", "braille"};
const char *dnames[] = {"mono", "16", "256", "true"};

void
fbinit(struct fb *f, int cols, int rows, int mode)
{
	static const int sx[] = {1, 1, 2, 2}, sy[] = {2, 2, 2, 4};

	cols = cols < 1 ? 1 : cols > 1000 ? 1000 : cols;
	rows = rows < 1 ? 1 : rows > 500 ? 500 : rows;
	f->cols = cols;
	f->rows = rows;
	f->mode = mode;
	f->sx = sx[mode];
	f->sy = sy[mode];
	f->w = cols * f->sx;
	f->h = rows * f->sy;
	if (!f->asp)
		f->asp = 2;
	free(f->px);
	free(f->txt);
	f->px = xalloc((size_t)f->w * f->h * sizeof *f->px);
	f->txt = xalloc((size_t)cols * rows * sizeof *f->txt);
	fbclip(f, 0, 0, cols, rows);
}

void
fbfree(struct fb *f)
{
	free(f->px);
	free(f->txt);
	memset(f, 0, sizeof *f);
}

void
fbclear(struct fb *f)
{
	memset(f->px, 0, (size_t)f->w * f->h * sizeof *f->px);
	memset(f->txt, 0, (size_t)f->cols * f->rows * sizeof *f->txt);
	fbclip(f, 0, 0, f->cols, f->rows);
}

void
fbclip(struct fb *f, int x, int y, int w, int h)
{
	f->cx0 = x < 0 ? 0 : x;
	f->cy0 = y < 0 ? 0 : y;
	f->cx1 = x + w > f->cols ? f->cols : x + w;
	f->cy1 = y + h > f->rows ? f->rows : y + h;
}

void
fbset(struct fb *f, int x, int y, uint32_t c)
{
	if (x < f->cx0 * f->sx || y < f->cy0 * f->sy || x >= f->cx1 * f->sx || y >= f->cy1 * f->sy)
		return;
	f->px[y * f->w + x] = c;
}

static int
clipl(double *x0, double *y0, double *x1, double *y1, double l, double t, double r, double b)
{
	double dx = *x1 - *x0, dy = *y1 - *y0, u0 = 0, u1 = 1, p[4], q[4], k;
	int i;

	p[0] = -dx; q[0] = *x0 - l;
	p[1] = dx; q[1] = r - *x0;
	p[2] = -dy; q[2] = *y0 - t;
	p[3] = dy; q[3] = b - *y0;
	for (i = 0; i < 4; i++) {
		if (p[i] == 0) {
			if (q[i] < 0)
				return 0;
			continue;
		}
		k = q[i] / p[i];
		if (p[i] < 0 && k > u0)
			u0 = k;
		if (p[i] > 0 && k < u1)
			u1 = k;
	}
	if (u0 > u1)
		return 0;
	*x1 = *x0 + u1 * dx;
	*y1 = *y0 + u1 * dy;
	*x0 += u0 * dx;
	*y0 += u0 * dy;
	return 1;
}

void
fbline(struct fb *f, double x0, double y0, double x1, double y1, uint32_t c)
{
	int x, y, X, Y, dx, dy, sx, sy, e, e2;

	if (!isfinite(x0) || !isfinite(y0) || !isfinite(x1) || !isfinite(y1))
		return;
	if (!clipl(&x0, &y0, &x1, &y1, f->cx0 * f->sx - 1, f->cy0 * f->sy - 1, f->cx1 * f->sx + 1, f->cy1 * f->sy + 1))
		return;
	x = (int)floor(x0);
	y = (int)floor(y0);
	X = (int)floor(x1);
	Y = (int)floor(y1);
	dx = abs(X - x);
	dy = -abs(Y - y);
	sx = x < X ? 1 : -1;
	sy = y < Y ? 1 : -1;
	e = dx + dy;
	for (;;) {
		fbset(f, x, y, c);
		if (x == X && y == Y)
			break;
		e2 = 2 * e;
		if (e2 >= dy) {
			e += dy;
			x += sx;
		}
		if (e2 <= dx) {
			e += dx;
			y += sy;
		}
	}
}

void
fbrect(struct fb *f, double x0, double y0, double x1, double y1, uint32_t c)
{
	fbline(f, x0, y0, x1, y0, c);
	fbline(f, x1, y0, x1, y1, c);
	fbline(f, x1, y1, x0, y1, c);
	fbline(f, x0, y1, x0, y0, c);
}

void
fbfill(struct fb *f, double x0, double y0, double x1, double y1, uint32_t c)
{
	int x, y, X0, Y0, X1, Y1;
	double t;

	if (!isfinite(x0) || !isfinite(y0) || !isfinite(x1) || !isfinite(y1))
		return;
	if (x0 > x1) {
		t = x0;
		x0 = x1;
		x1 = t;
	}
	if (y0 > y1) {
		t = y0;
		y0 = y1;
		y1 = t;
	}
	X0 = x0 < f->cx0 * f->sx ? f->cx0 * f->sx : (int)floor(x0);
	Y0 = y0 < f->cy0 * f->sy ? f->cy0 * f->sy : (int)floor(y0);
	X1 = x1 >= f->cx1 * f->sx ? f->cx1 * f->sx - 1 : (int)floor(x1);
	Y1 = y1 >= f->cy1 * f->sy ? f->cy1 * f->sy - 1 : (int)floor(y1);
	for (y = Y0; y <= Y1; y++)
		for (x = X0; x <= X1; x++)
			fbset(f, x, y, c);
}

void
fbcirc(struct fb *f, double cx, double cy, double r, uint32_t c, int fill)
{
	double ry = r * f->sy / (f->sx * f->asp), a, y, w;
	int i, n;

	if (!(r >= 0) || r > 1e5 || !isfinite(cx) || !isfinite(cy))
		return;
	if (fill) {
		for (y = floor(cy - ry); y <= cy + ry; y++) {
			if (y < 0 || y >= f->h)
				continue;
			a = ry > 0 ? (y - cy) / ry : 0;
			if (fabs(a) > 1)
				continue;
			w = r * sqrt(1 - a * a);
			fbfill(f, cx - w, y, cx + w, y, c);
		}
		return;
	}
	n = 8 + (int)(4 * r);
	n = n > 2000 ? 2000 : n;
	for (i = 0; i < n; i++)
		fbline(f, cx + r * cos(6.2831853 * i / n), cy + ry * sin(6.2831853 * i / n),
			cx + r * cos(6.2831853 * (i + 1) / n), cy + ry * sin(6.2831853 * (i + 1) / n), c);
}

static int
dcmp(const void *a, const void *b)
{
	double x = *(const double *)a, y = *(const double *)b;

	return (x > y) - (x < y);
}

void
fbpolys(struct fb *f, const double *xy, const int *ring, int nr, uint32_t c)
{
	int y, i, j, k, n, a, cap = 64;
	double *x = xalloc(cap * sizeof *x), yy, x0, y0, x1, y1, lo = 1e300, hi = -1e300;

	for (i = 0, k = 0; i < nr; i++)
		for (j = 0; j < ring[i]; j++, k++) {
			if (xy[2 * k + 1] < lo)
				lo = xy[2 * k + 1];
			if (xy[2 * k + 1] > hi)
				hi = xy[2 * k + 1];
		}
	a = f->cy0 * f->sy;
	if (lo > a)
		a = lo > 1e6 ? 1000000 : (int)lo;
	for (y = a; y < f->cy1 * f->sy && y <= hi; y++) {
		yy = y + 0.5;
		n = 0;
		for (i = 0, k = 0; i < nr; k += ring[i++])
			for (j = 0; j < ring[i]; j++) {
				int q = (j + 1) % ring[i];
				x0 = xy[2 * (k + j)];
				y0 = xy[2 * (k + j) + 1];
				x1 = xy[2 * (k + q)];
				y1 = xy[2 * (k + q) + 1];
				if ((y0 <= yy) == (y1 <= yy))
					continue;
				if (n == cap) {
					x = realloc(x, (cap *= 2) * sizeof *x);
					if (!x)
						die(EFAIL, "out of memory");
				}
				x[n++] = x0 + (yy - y0) * (x1 - x0) / (y1 - y0);
			}
		qsort(x, n, sizeof *x, dcmp);
		for (i = 0; i + 1 < n; i += 2) {
			int X = (int)ceil((x[i] < -1 ? -1 : x[i]) - 0.5), E = (int)floor((x[i + 1] > f->w + 1 ? f->w + 1 : x[i + 1]) - 0.5);
			for (; X <= E; X++)
				fbset(f, X, y, c);
		}
	}
	free(x);
}

void
fbpoly(struct fb *f, const double *xy, int n, uint32_t c)
{
	fbpolys(f, xy, &n, 1, c);
}

uint32_t
u8get(const char **s)
{
	const unsigned char *p = (const unsigned char *)*s;
	uint32_t c = *p;
	int n;

	if (c < 0x80)
		n = 0;
	else if (c >= 0xc2 && c < 0xe0)
		n = 1, c &= 31;
	else if (c >= 0xe0 && c < 0xf0)
		n = 2, c &= 15;
	else if (c >= 0xf0 && c < 0xf5)
		n = 3, c &= 7;
	else {
		(*s)++;
		return '?';
	}
	for (p++; n; n--, p++) {
		if ((*p & 0xc0) != 0x80) {
			*s = (const char *)p;
			return '?';
		}
		c = c << 6 | (*p & 63);
	}
	*s = (const char *)p;
	return c;
}

int
u8put(char *b, uint32_t c)
{
	if (c < 0x80) {
		b[0] = c;
		return 1;
	}
	if (c < 0x800) {
		b[0] = 0xc0 | c >> 6;
		b[1] = 0x80 | (c & 63);
		return 2;
	}
	if (c < 0x10000) {
		b[0] = 0xe0 | c >> 12;
		b[1] = 0x80 | (c >> 6 & 63);
		b[2] = 0x80 | (c & 63);
		return 3;
	}
	b[0] = 0xf0 | c >> 18;
	b[1] = 0x80 | (c >> 12 & 63);
	b[2] = 0x80 | (c >> 6 & 63);
	b[3] = 0x80 | (c & 63);
	return 4;
}

static int
wide(uint32_t c)
{
	return (c >= 0x1100 && c <= 0x115f) || (c >= 0x2e80 && c <= 0xa4cf) || (c >= 0xac00 && c <= 0xd7a3) ||
		(c >= 0xf900 && c <= 0xfaff) || (c >= 0xfe30 && c <= 0xfe6f) || (c >= 0xff00 && c <= 0xff60) || (c >= 0x1f000 && c <= 0x1ffff) || c >= 0x20000;
}

static int
zero(uint32_t c)
{
	return (c >= 0x300 && c <= 0x36f) || (c >= 0x200b && c <= 0x200f) || (c >= 0xfe00 && c <= 0xfe0f) || c == 0xfeff || (c >= 0x202a && c <= 0x202e);
}

void
fbputc(struct fb *f, int col, int row, uint32_t cp, uint32_t fg, uint32_t bg)
{
	struct cell *c;

	if (col < f->cx0 || row < f->cy0 || col >= f->cx1 || row >= f->cy1)
		return;
	if (cp < 32 || (cp >= 0x7f && cp < 0xa0) || wide(cp))
		cp = '?';
	c = &f->txt[row * f->cols + col];
	c->cp = cp;
	c->fg = fg;
	c->bg = bg;
}

int
fbtext(struct fb *f, int col, int row, uint32_t fg, uint32_t bg, const char *fmt, ...)
{
	char b[LMAX];
	const char *s = b;
	va_list ap;
	uint32_t c;
	int n = 0;

	va_start(ap, fmt);
	vsnprintf(b, sizeof b, fmt, ap);
	va_end(ap);
	while (*s) {
		c = u8get(&s);
		if (zero(c))
			continue;
		fbputc(f, col + n, row, c, fg, bg);
		n++;
	}
	return n;
}

void
fbcells(const struct fb *f, struct cell *out)
{
	static const uint32_t quad[] = {' ', 0x2598, 0x259d, 0x2580, 0x2596, 0x258c, 0x259e, 0x259b, 0x2597, 0x259a, 0x2590, 0x259c, 0x2584, 0x2599, 0x259f, 0x2588};
	static const int bb[4][2] = {{1, 8}, {2, 16}, {4, 32}, {64, 128}};
	int r, c, i, j, n, m, k, best;
	uint32_t p[8], q, col[8];
	int cnt[8];
	struct cell *o;

	for (r = 0; r < f->rows; r++)
		for (c = 0; c < f->cols; c++) {
			o = &out[r * f->cols + c];
			o->cp = ' ';
			o->fg = o->bg = 0;
			if (f->txt[r * f->cols + c].cp) {
				*o = f->txt[r * f->cols + c];
				continue;
			}
			m = n = 0;
			for (j = 0; j < f->sy; j++)
				for (i = 0; i < f->sx; i++) {
					q = p[j * f->sx + i] = f->px[(r * f->sy + j) * f->w + c * f->sx + i];
					if (!q)
						continue;
					m |= 1 << (j * f->sx + i);
					for (k = 0; k < n && col[k] != q; k++)
						;
					if (k == n) {
						col[n] = q;
						cnt[n++] = 0;
					}
					cnt[k]++;
				}
			if (!m)
				continue;
			for (k = best = 0; k < n; k++)
				if (cnt[k] > cnt[best])
					best = k;
			if (f->mode == MBRAILLE)
				for (k = 0; k < n; k++)
					if ((col[k] >> 16 & 255) + (col[k] >> 8 & 255) + (col[k] & 255) > (col[best] >> 16 & 255) + (col[best] >> 8 & 255) + (col[best] & 255))
						best = k;
			o->fg = col[best];
			if (f->mode == MASCII)
				o->cp = m == 1 ? '\'' : m == 2 ? '.' : ':';
			else if (f->mode == MHALF) {
				if (m == 3 && p[0] == p[1])
					o->cp = 0x2588;
				else {
					o->cp = m == 2 ? 0x2584 : 0x2580;
					o->fg = m == 2 ? p[1] : p[0];
					o->bg = m == 3 ? p[1] : 0;
				}
			} else if (f->mode == MQUAD) {
				if (m == 15 && n > 1) {
					for (k = 0, m = 0; k < 4; k++)
						if (p[k] == o->fg)
							m |= 1 << k;
					for (k = 0, i = -1; k < n; k++)
						if (k != best && (i < 0 || cnt[k] > cnt[i]))
							i = k;
					o->bg = col[i];
				}
				o->cp = quad[m];
			} else {
				for (j = k = 0; j < 4; j++)
					for (i = 0; i < 2; i++)
						if (p[j * 2 + i])
							k |= bb[j][i];
				o->cp = 0x2800 + k;
			}
		}
}

uint32_t
cmap(int m, double x)
{
	static const unsigned char v[3][9][3] = {
		{{68, 1, 84}, {71, 44, 122}, {59, 81, 139}, {44, 113, 142}, {33, 144, 141}, {39, 173, 129}, {92, 200, 99}, {170, 220, 50}, {253, 231, 37}},
		{{40, 40, 40}, {66, 66, 66}, {93, 93, 93}, {120, 120, 120}, {147, 147, 147}, {174, 174, 174}, {201, 201, 201}, {228, 228, 228}, {255, 255, 255}},
		{{20, 11, 53}, {70, 10, 93}, {120, 28, 109}, {165, 44, 96}, {207, 68, 70}, {237, 105, 37}, {251, 155, 6}, {247, 209, 60}, {252, 255, 164}}
	};
	int i;
	double f;

	if (isnan(x))
		return RGB(90, 90, 90);
	x = x < 0 ? 0 : x > 1 ? 1 : x;
	i = (int)(x * 8);
	i = i > 7 ? 7 : i;
	f = x * 8 - i;
	m = m < 0 || m > 2 ? 0 : m;
	return RGB((int)(v[m][i][0] + f * (v[m][i + 1][0] - v[m][i][0])), (int)(v[m][i][1] + f * (v[m][i + 1][1] - v[m][i][1])), (int)(v[m][i][2] + f * (v[m][i + 1][2] - v[m][i][2])));
}

uint32_t
chash(const char *s)
{
	static const uint32_t pal[] = {
		RGB(86, 180, 233), RGB(230, 159, 0), RGB(0, 158, 115), RGB(240, 228, 66), RGB(204, 121, 167), RGB(213, 94, 0),
		RGB(148, 203, 236), RGB(170, 220, 120), RGB(200, 160, 255), RGB(255, 170, 150)
	};
	uint32_t h = 2166136261u;

	while (*s)
		h = (h ^ (unsigned char)*s++) * 16777619u;
	return pal[(h >> 8) % LEN(pal)];
}

uint32_t
cdim(uint32_t c, double k)
{
	return RGB((int)((c >> 16 & 255) * k), (int)((c >> 8 & 255) * k), (int)((c & 255) * k));
}

double
axpos(const struct axis *a, double v)
{
	if (a->log)
		return v > 0 ? (log(v) - log(a->lo)) / (log(a->hi) - log(a->lo)) : NAN;
	return (v - a->lo) / (a->hi - a->lo);
}

void
axfit(struct axis *a, double lo, double hi)
{
	double d;

	if (a->log) {
		if (!(lo > 0))
			lo = hi > 0 ? hi / 1000 : 0.1;
		if (!(hi > lo))
			hi = lo * 10;
		a->lo = pow(10, floor(log10(lo) + 1e-9));
		a->hi = pow(10, ceil(log10(hi) - 1e-9));
		if (!(a->hi > a->lo))
			a->hi = a->lo * 10;
		return;
	}
	if (!isfinite(lo) || !isfinite(hi)) {
		lo = 0;
		hi = 1;
	}
	if (hi - lo < 1e-9 * (fabs(hi) + fabs(lo)) || hi == lo) {
		d = fabs(hi) > 0 ? fabs(hi) * 0.1 : 1;
		lo -= d;
		hi += d;
	}
	a->lo = lo;
	a->hi = hi;
}

int
axticks(const struct axis *a, double *v, int max)
{
	static const double ts[] = {1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 900, 1800, 3600, 7200, 10800, 21600, 43200, 86400, 172800, 604800, 2592000, 7776000, 31536000};
	double r = a->hi - a->lo, s, x;
	int n = 0, i;

	if (max < 1 || !(r > 0))
		return 0;
	if (a->log) {
		for (x = a->lo; x <= a->hi * 1.0001 && n < max; x *= 10)
			v[n++] = x;
		return n;
	}
	s = pow(10, floor(log10(r / max)));
	if (r / s > max)
		s *= r / (2 * s) <= max ? 2 : r / (5 * s) <= max ? 5 : 10;
	if (a->time && r / max >= 1) {
		for (i = 0; i < LEN(ts) - 1 && r / ts[i] > max; i++)
			;
		s = ts[i];
	}
	for (x = ceil(a->lo / s - 1e-9) * s; x <= a->hi + s * 1e-9 && n < max + 1; x += s)
		v[n++] = fabs(x) < s * 1e-9 ? 0 : x;
	return n;
}

void
axlabel(const struct axis *a, double v, char *b, size_t n)
{
	time_t t;
	struct tm tm;
	double r = a->hi - a->lo;

	if (!a->time) {
		if (fabs(v) >= 1e6 || (v != 0 && fabs(v) < 1e-3))
			snprintf(b, n, "%.1e", v);
		else
			snprintf(b, n, "%.5g", v);
		return;
	}
	t = (time_t)floor(v + 0.5);
	gmtime_r(&t, &tm);
	if (r > 3 * 86400)
		strftime(b, n, "%m-%d", &tm);
	else
		strftime(b, n, r > 600 ? "%H:%M" : "%H:%M:%S", &tm);
}

double
plx(const struct plot *p, double v)
{
	return p->x * p->f->sx + axpos(&p->ax, v) * (p->w * p->f->sx - 1) + 0.5;
}

double
ply(const struct plot *p, double v)
{
	return p->y * p->f->sy + (1 - axpos(&p->ay, v)) * (p->h * p->f->sy - 1) + 0.5;
}

void
plaxes(struct plot *p, const char *xl, const char *yl, uint32_t c)
{
	double v[32];
	char b[64];
	int i, n, w, ml = 0, r, c0;
	struct fb *f = p->f;

	n = axticks(&p->ay, v, p->h / 3 < 1 ? 1 : p->h / 3 > 30 ? 30 : p->h / 3);
	for (i = 0; i < n; i++) {
		axlabel(&p->ay, v[i], b, sizeof b);
		w = (int)strlen(b);
		ml = w > ml ? w : ml;
	}
	if (ml + 2 < p->w) {
		p->x += ml + 1;
		p->w -= ml + 1;
	}
	if (p->h > 4)
		p->h -= 1;
	for (i = 0; i < n; i++) {
		axlabel(&p->ay, v[i], b, sizeof b);
		r = (int)(ply(p, v[i]) / f->sy);
		if (r < p->y || r >= p->y + p->h)
			continue;
		fbtext(f, p->x - 1 - (int)strlen(b), r, c, 0, "%s", b);
		fbputc(f, p->x - 1, r, 0x2524, c, 0);
	}
	for (i = p->y; i < p->y + p->h; i++)
		if (!f->txt[i * f->cols + p->x - 1].cp)
			fbputc(f, p->x - 1, i, 0x2502, c, 0);
	n = xl && !*xl ? 0 : axticks(&p->ax, v, p->w / 10 < 1 ? 1 : p->w / 10 > 30 ? 30 : p->w / 10);
	r = p->y + p->h;
	c0 = p->x;
	for (i = 0; i < n; i++) {
		axlabel(&p->ax, v[i], b, sizeof b);
		w = (int)(plx(p, v[i]) / f->sx) - (int)strlen(b) / 2;
		if (w < c0 || w + (int)strlen(b) > p->x + p->w)
			continue;
		fbtext(f, w, r, c, 0, "%s", b);
		c0 = w + (int)strlen(b) + 1;
	}
	if (xl && c0 + (int)strlen(xl) < p->x + p->w)
		fbtext(f, p->x + p->w - (int)strlen(xl), r, c, 0, "%s", xl);
	if (yl && *yl)
		fbtext(f, p->x, p->y, c, 0, "%s", yl);
}

static struct termios told;
static int tfd = -1, ttyup;

void
trestore(void)
{
	static const char s[] = "\033[0m\033[?25h\033[?7h\033[?1049l";
	ssize_t k;

	if (!ttyup)
		return;
	ttyup = 0;
	k = write(tfd, s, sizeof s - 1);
	(void)k;
	tcsetattr(tfd, TCSAFLUSH, &told);
}

static void
onwinch(int s)
{
	(void)s;
	winch = 1;
}

static void
onquit(int s)
{
	(void)s;
	quit = 1;
}

static void
oncrash(int s)
{
	trestore();
	signal(s, SIG_DFL);
	raise(s);
}

int
tdepth(void)
{
	const char *t = getenv("TERM"), *c = getenv("COLORTERM"), *n = getenv("NO_COLOR");

	if ((n && *n) || !t || !strcmp(t, "dumb") || !strncmp(t, "vt", 2))
		return DMONO;
	if (c && (!strcmp(c, "truecolor") || !strcmp(c, "24bit")))
		return DTRUE;
	if (strstr(t, "256color"))
		return D256;
	return D16;
}

int
tutf8(void)
{
	const char *e = getenv("LC_ALL");

	if (!e || !*e)
		e = getenv("LC_CTYPE");
	if (!e || !*e)
		e = getenv("LANG");
	return e && (strstr(e, "UTF-8") || strstr(e, "utf8") || strstr(e, "UTF8") || strstr(e, "utf-8"));
}

int
tmode(void)
{
	const char *t = getenv("TERM");

	if (!tutf8())
		return MASCII;
	return t && !strcmp(t, "linux") ? MHALF : MBRAILLE;
}

void
tsize(struct term *t)
{
	struct winsize w;

	t->cols = 80;
	t->rows = 24;
	if (ioctl(t->fd, TIOCGWINSZ, &w) == 0 && w.ws_col > 0 && w.ws_row > 0) {
		t->cols = w.ws_col > 1000 ? 1000 : w.ws_col;
		t->rows = w.ws_row > 500 ? 500 : w.ws_row;
	}
	winch = 0;
}

int
tinit(struct term *t, int fd, int depth, int uni)
{
	struct termios n;
	struct sigaction sa;
	static const int cr[] = {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT};
	int i;

	memset(t, 0, sizeof *t);
	t->fd = fd;
	t->depth = depth;
	t->uni = uni;
	if (tcgetattr(fd, &told))
		return -1;
	tfd = fd;
	n = told;
	n.c_iflag &= ~(unsigned)(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
	n.c_lflag &= ~(unsigned)(ECHO | ICANON | IEXTEN | ISIG);
	n.c_cc[VMIN] = 0;
	n.c_cc[VTIME] = 0;
	if (tcsetattr(fd, TCSAFLUSH, &n))
		return -1;
	ttyup = 1;
	atexit(trestore);
	memset(&sa, 0, sizeof sa);
	sa.sa_handler = onwinch;
	sigaction(SIGWINCH, &sa, 0);
	for (i = 0; i < LEN(cr); i++)
		signal(cr[i], oncrash);
	sigs();
	sa.sa_handler = onquit;
	sigaction(SIGQUIT, &sa, 0);
	sigaction(SIGHUP, &sa, 0);
	tsize(t);
	t->up = 1;
	if (wrall(fd, "\033[?1049h\033[?25l\033[?7l\033[2J", 23))
		return -1;
	return 0;
}

static void
to(struct term *t, const char *s, size_t n)
{
	if (t->on + n > t->ocap) {
		t->ocap = t->ocap * 2 + n + 4096;
		t->ob = realloc(t->ob, t->ocap);
		if (!t->ob)
			die(EFAIL, "out of memory");
	}
	memcpy(t->ob + t->on, s, n);
	t->on += n;
}

static const unsigned char vga[16][3] = {
	{0, 0, 0}, {170, 0, 0}, {0, 170, 0}, {170, 85, 0}, {0, 0, 170}, {170, 0, 170}, {0, 170, 170}, {170, 170, 170},
	{85, 85, 85}, {255, 85, 85}, {85, 255, 85}, {255, 255, 85}, {85, 85, 255}, {255, 85, 255}, {85, 255, 255}, {255, 255, 255}
};

static int
q16(uint32_t c)
{
	int r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255, i, d, best = 7, bd = 1 << 30;

	if (!(c & 0xffffff))
		return 0;
	for (i = 1; i < 16; i++) {
		d = 3 * (r - vga[i][0]) * (r - vga[i][0]) + 4 * (g - vga[i][1]) * (g - vga[i][1]) + 2 * (b - vga[i][2]) * (b - vga[i][2]);
		if (d < bd) {
			bd = d;
			best = i;
		}
	}
	return best;
}

static int
q256(uint32_t c)
{
	int r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255;

	if (abs(r - g) < 8 && abs(g - b) < 8) {
		if (r < 8)
			return 16;
		if (r > 247)
			return 231;
		return 232 + (r - 8) * 24 / 240;
	}
	return 16 + 36 * ((r * 5 + 127) / 255) + 6 * ((g * 5 + 127) / 255) + (b * 5 + 127) / 255;
}

static int
sgr(char *b, int depth, uint32_t c, int bg)
{
	int i;

	if (!c)
		return sprintf(b, "%d", bg ? 49 : 39);
	if (depth == DTRUE)
		return sprintf(b, "%d;2;%d;%d;%d", bg ? 48 : 38, c >> 16 & 255, c >> 8 & 255, c & 255);
	if (depth == D256)
		return sprintf(b, "%d;5;%d", bg ? 48 : 38, q256(c));
	i = q16(c);
	if (bg)
		return sprintf(b, "%d", 40 + (i & 7));
	return sprintf(b, "%d;%d", i > 7 ? 1 : 22, 30 + (i & 7));
}

uint32_t
asciify(uint32_t c)
{
	if (c < 0x80)
		return c;
	if (c == 0x2502 || c == 0x2503)
		return '|';
	if (c == 0x2500 || c == 0x2501)
		return '-';
	if (c >= 0x2500 && c < 0x2580)
		return '+';
	if (c == 0x2588 || c == 0x2593)
		return '#';
	if (c == 0x2591)
		return '/';
	if (c >= 0x2580 && c < 0x25a0)
		return c == 0x2580 ? '\'' : c == 0x2584 ? '.' : ':';
	if (c > 0x2800 && c < 0x2900)
		return ':';
	if (c == 0x2800)
		return ' ';
	if (c == 0xb5 || c == 0x3bc)
		return 'u';
	if (c == 0x25cf || c == 0x2022 || c == 0xb7)
		return '*';
	if (c == 0x2191 || c == 0x25b2)
		return '^';
	return '?';
}

void
tdraw(struct term *t, const struct cell *c, int cols, int rows)
{
	int r, k, px = -1, py = -1, n, full = 0;
	uint32_t fg = 0xffffffff, bg = 0xffffffff;
	char b[96], s[2][32];
	struct cell x;

	if (t->cc != cols || t->cr != rows || !t->cur) {
		free(t->cur);
		t->cur = xalloc((size_t)cols * rows * sizeof *t->cur);
		t->cc = cols;
		t->cr = rows;
		full = 1;
	}
	t->on = 0;
	if (full)
		to(t, "\033[0m\033[2J", 8);
	for (r = 0; r < rows; r++)
		for (k = 0; k < cols; k++) {
			x = c[r * cols + k];
			if (!t->uni)
				x.cp = asciify(x.cp);
			if (t->depth == DMONO)
				x.fg = x.bg = 0;
			if (!full && !memcmp(&t->cur[r * cols + k], &x, sizeof x))
				continue;
			if (full && x.cp == ' ' && !x.bg) {
				t->cur[r * cols + k] = x;
				continue;
			}
			t->cur[r * cols + k] = x;
			if (py != r || px != k) {
				if (py == r && k > px && k - px < 4) {
					n = sprintf(b, "\033[%dC", k - px);
				} else
					n = sprintf(b, "\033[%d;%dH", r + 1, k + 1);
				to(t, b, n);
			}
			if (t->depth != DMONO && (x.fg != fg || x.bg != bg)) {
				sgr(s[0], t->depth, x.fg, 0);
				sgr(s[1], t->depth, x.bg, 1);
				if (x.fg != fg && x.bg != bg)
					n = sprintf(b, "\033[%s;%sm", s[0], s[1]);
				else
					n = sprintf(b, "\033[%sm", x.fg != fg ? s[0] : s[1]);
				to(t, b, n);
				fg = x.fg;
				bg = x.bg;
			}
			n = u8put(b, x.cp ? x.cp : ' ');
			to(t, b, n);
			px = k + 1;
			py = r;
		}
	if (!t->on)
		return;
	if (t->depth != DMONO)
		to(t, "\033[0m", 4);
	t->bytes += t->on;
	for (n = 0; n < (int)t->on; ) {
		ssize_t w = write(t->fd, t->ob + n, t->on - n);
		if (w > 0)
			n += w;
		else if (w < 0 && errno == EAGAIN) {
			struct pollfd p;
			p.fd = t->fd;
			p.events = POLLOUT;
			poll(&p, 1, 100);
		} else if (!(w < 0 && errno == EINTR) || quit)
			break;
	}
}

void
tfini(struct term *t)
{
	if (t->up)
		trestore();
	free(t->cur);
	free(t->ob);
	memset(t, 0, sizeof *t);
}

void
tdump(FILE *f, const struct cell *c, int cols, int rows)
{
	int r, k, n;
	char b[8];

	for (r = 0; r < rows; r++) {
		for (n = cols; n > 0 && (c[r * cols + n - 1].cp == ' ' || !c[r * cols + n - 1].cp) && !c[r * cols + n - 1].bg; n--)
			;
		for (k = 0; k < n; k++) {
			int l = u8put(b, c[r * cols + k].cp ? c[r * cols + k].cp : ' ');
			fwrite(b, 1, l, f);
		}
		putc('\n', f);
	}
}

static void
hexc(char *b, uint32_t c)
{
	if (c)
		sprintf(b, "%06x", (unsigned)(c & 0xffffff));
	else
		strcpy(b, "-");
}

void
tframe(FILE *f, const struct cell *c, int cols, int rows, struct cell *prev, long seq, int64_t t)
{
	int r, k, e;
	char b[32], fg[8], bg[8];
	const struct cell *x;

	fprintf(f, "F\t%ld\t%s\t%d\t%d\t%s\n", seq, tfmt(b, t), cols, rows, prev ? "diff" : "full");
	for (r = 0; r < rows; r++)
		for (k = 0; k < cols; k = e) {
			x = &c[r * cols + k];
			e = k + 1;
			if (prev ? !memcmp(x, &prev[r * cols + k], sizeof *x) : x->cp == ' ' && !x->bg)
				continue;
			while (e < cols && c[r * cols + e].fg == x->fg && c[r * cols + e].bg == x->bg &&
				(prev ? memcmp(&c[r * cols + e], &prev[r * cols + e], sizeof *x) != 0 : c[r * cols + e].cp != ' ' || c[r * cols + e].bg))
				e++;
			hexc(fg, x->fg);
			hexc(bg, x->bg);
			fprintf(f, "C\t%d\t%d\t%s\t%s\t", r, k, fg, bg);
			for (; x < &c[r * cols + e]; x++)
				fwrite(b, 1, u8put(b, x->cp ? x->cp : ' '), f);
			putc('\n', f);
		}
	fprintf(f, "E\t%ld\n", seq);
}

int
open_tty(void)
{
	return open("/dev/tty", O_RDWR | O_NOCTTY | O_CLOEXEC);
}
