/*
 * Copyright (C) 2026 Ivan Gaydardzhiev
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "views.h"
#include <sys/mman.h>
#include <time.h>

#define ER 6371008.8
#define PI 3.14159265358979323846
#define RAD (PI / 180)
#define E7 1e-7
#define MLAT 85.0511287798066
#define NONE 0xffffffffu

double
gdist(double la1, double lo1, double la2, double lo2)
{
	double a = sin((la2 - la1) * RAD / 2), b = sin((lo2 - lo1) * RAD / 2);

	a = a * a + cos(la1 * RAD) * cos(la2 * RAD) * b * b;
	return 2 * ER * asin(sqrt(a > 1 ? 1 : a));
}

static double
ncol(int64_t row, double size)
{
	double m = (row + 0.5) * size / ER, n;

	if (fabs(m) >= PI / 2)
		return 1;
	n = floor(2 * PI * ER * cos(m) / size + 0.5);
	return n < 1 ? 1 : n;
}

void
cellof(double lat, double lon, double size, int64_t *row, int64_t *col)
{
	double n;

	*row = (int64_t)floor(lat * RAD * ER / size);
	n = ncol(*row, size);
	lon = fmod(lon + 180, 360);
	if (lon < 0)
		lon += 360;
	*col = (int64_t)floor(lon / 360 * n);
	if (*col >= n)
		*col = (int64_t)n - 1;
}

int
cellbox(int64_t row, int64_t col, double size, double *la0, double *lo0, double *la1, double *lo1)
{
	double n = ncol(row, size);

	*la0 = row * size / ER / RAD;
	*la1 = (row + 1) * size / ER / RAD;
	*la0 = *la0 < -90 ? -90 : *la0;
	*la1 = *la1 > 90 ? 90 : *la1;
	*lo0 = col / n * 360 - 180;
	*lo1 = (col + 1) / n * 360 - 180;
	return col >= 0 && col < n && *la0 < *la1 ? 0 : -1;
}

double
celllat(int64_t row, double size)
{
	return (row + 0.5) * size / ER / RAD;
}

double
celllon(int64_t row, int64_t col, double size)
{
	return (col + 0.5) / ncol(row, size) * 360 - 180;
}

enum { PEQUI, PMERC, PLOCAL };
static const char *pnames[] = {"equi", "merc", "local"};

static int
fwd(int p, double la0, double lo0, double la, double lo, double *x, double *y)
{
	double c, k, dl = (lo - lo0) * RAD;

	if (p == PEQUI) {
		*x = ER * dl;
		*y = ER * la * RAD;
		return 0;
	}
	if (p == PMERC) {
		la = la > MLAT ? MLAT : la < -MLAT ? -MLAT : la;
		*x = ER * dl;
		*y = ER * log(tan(PI / 4 + la * RAD / 2));
		return 0;
	}
	la *= RAD;
	la0 *= RAD;
	c = sin(la0) * sin(la) + cos(la0) * cos(la) * cos(dl);
	c = c > 1 ? 1 : c < -1 ? -1 : c;
	if (c > 0.99) {
		double a = sin((la - la0) / 2), b = sin(dl / 2);
		c = 2 * asin(sqrt(a * a + cos(la) * cos(la0) * b * b));
	} else
		c = acos(c);
	if (c > PI - 1e-6)
		return -1;
	k = c < 1e-12 ? 1 : c / sin(c);
	*x = ER * k * cos(la) * sin(dl);
	*y = ER * k * (cos(la0) * sin(la) - sin(la0) * cos(la) * cos(dl));
	return 0;
}

static int
inv(int p, double la0, double lo0, double x, double y, double *la, double *lo)
{
	double r, c;

	x /= ER;
	y /= ER;
	if (p == PEQUI) {
		*lo = lo0 + x / RAD;
		*la = y / RAD;
		return fabs(*la) > 90 ? -1 : 0;
	}
	if (p == PMERC) {
		*lo = lo0 + x / RAD;
		*la = (2 * atan(exp(y)) - PI / 2) / RAD;
		return fabs(*la) > MLAT + 1e-9 ? -1 : 0;
	}
	r = c = sqrt(x * x + y * y);
	if (c > PI)
		return -1;
	if (c < 1e-15) {
		*la = la0;
		*lo = lo0;
		return 0;
	}
	la0 *= RAD;
	*la = cos(c) * sin(la0) + y * sin(c) * cos(la0) / r;
	*la = asin(*la > 1 ? 1 : *la < -1 ? -1 : *la) / RAD;
	*lo = lo0 + atan2(x * sin(c), r * cos(la0) * cos(c) - y * sin(la0) * sin(c)) / RAD;
	return 0;
}

enum { CLAND, CLAKE, CRIVER, CCOAST, CBORDER, CROAD, CRAIL, CBUILD, CPLACE, COTHER, NCLS };
static const char *cls[] = {"land", "lake", "river", "coast", "border", "road", "rail", "building", "place", "other"};

struct buf {
	unsigned char *p;
	size_t n, cap;
};

static void
bput(struct buf *b, const void *d, size_t n)
{
	if (b->n + n > b->cap) {
		b->cap = b->cap * 2 + n + 4096;
		b->p = realloc(b->p, b->cap);
		if (!b->p)
			die(EFAIL, "out of memory");
	}
	if (n)
		memcpy(b->p + b->n, d, n);
	b->n += n;
}

static void
b32(struct buf *b, uint32_t x)
{
	unsigned char c[4];

	c[0] = x;
	c[1] = x >> 8;
	c[2] = x >> 16;
	c[3] = x >> 24;
	bput(b, c, 4);
}

static void
b16(struct buf *b, unsigned x)
{
	unsigned char c[2];

	c[0] = x;
	c[1] = x >> 8;
	bput(b, c, 2);
}

static void
bvar(struct buf *b, uint64_t x)
{
	unsigned char c;

	do {
		c = x & 127;
		x >>= 7;
		c |= x ? 128 : 0;
		bput(b, &c, 1);
	} while (x);
}

static uint32_t
g32(const unsigned char *p)
{
	return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static unsigned
g16(const unsigned char *p)
{
	return p[0] | (unsigned)p[1] << 8;
}

struct lvl {
	uint32_t tol, q, nf, fo, io, ni;
	unsigned nx, ny;
};

struct rmap {
	unsigned char *p;
	size_t n;
	int nl;
	struct lvl l[8];
	int32_t b[4];
	const char *str;
	uint32_t ns;
	const char *meta[3];
	unsigned char *seen;
};

static int
within(const struct rmap *m, uint64_t off, uint64_t len)
{
	return off <= m->n && len <= m->n - off;
}

static const char *
rmopen(struct rmap *m, const char *path)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC), i, k;
	struct stat st;
	uint32_t so, j, mx = 0;
	const unsigned char *q;

	memset(m, 0, sizeof *m);
	if (fd < 0)
		return strerror(errno);
	if (fstat(fd, &st) || st.st_size < 32 || st.st_size > 0x7fffffff) {
		close(fd);
		return "not an rmap file";
	}
	m->n = st.st_size;
	m->p = mmap(0, m->n, PROT_READ, MAP_PRIVATE, fd, 0);
	close(fd);
	if (m->p == MAP_FAILED) {
		m->p = 0;
		return strerror(errno);
	}
	if (memcmp(m->p, "RMAP", 4) || g16(m->p + 4) != 1)
		return "not an rmap file of version 1";
	m->nl = g16(m->p + 6);
	for (i = 0; i < 4; i++)
		m->b[i] = (int32_t)g32(m->p + 8 + 4 * i);
	so = g32(m->p + 24);
	m->ns = g32(m->p + 28);
	if (m->nl < 1 || m->nl > 8 || !within(m, 32, 32 * m->nl) || !within(m, so, m->ns) || !m->ns || m->p[so + m->ns - 1] || m->b[0] > m->b[2] || m->b[1] > m->b[3])
		return "damaged header";
	m->str = (const char *)m->p + so;
	for (i = 0, j = 0; i < 3; i++) {
		if (j >= m->ns)
			return "damaged strings";
		m->meta[i] = m->str + j;
		j += strlen(m->str + j) + 1;
	}
	for (i = 0; i < m->nl; i++) {
		struct lvl *l = &m->l[i];
		q = m->p + 32 + 32 * i;
		l->tol = g32(q);
		l->q = g32(q + 4);
		l->nf = g32(q + 8);
		l->fo = g32(q + 12);
		l->nx = g16(q + 16);
		l->ny = g16(q + 18);
		l->io = g32(q + 20);
		l->ni = g32(q + 24);
		if (!l->q || l->q > 100000000 || !within(m, l->fo, (uint64_t)l->nf * 32) || !l->nx || !l->ny || !within(m, l->io, ((uint64_t)l->nx * l->ny + 1 + l->ni) * 4))
			return "damaged level";
		for (j = 0; j < l->nf; j++) {
			q = m->p + l->fo + 32 * j;
			if (q[0] >= NCLS || q[2] > 2 || !within(m, g32(q + 24), g32(q + 28)) || (g32(q + 4) != NONE && g32(q + 4) >= m->ns))
				return "damaged feature";
		}
		k = l->nx * l->ny;
		for (j = 0; j <= (uint32_t)k; j++)
			if (g32(m->p + l->io + 4 * j) > l->ni || (j && g32(m->p + l->io + 4 * j) < g32(m->p + l->io + 4 * j - 4)))
				return "damaged index";
		for (j = 0; j < l->ni; j++)
			if (g32(m->p + l->io + 4 * (k + 1 + j)) >= l->nf)
				return "damaged index";
		mx = l->nf > mx ? l->nf : mx;
	}
	m->seen = xalloc(mx + 1);
	return 0;
}

static void
rmclose(struct rmap *m)
{
	if (m->p)
		munmap(m->p, m->n);
	free(m->seen);
	memset(m, 0, sizeof *m);
}

static int
gvar(const unsigned char **p, const unsigned char *e, uint64_t *x)
{
	int s = 0;

	*x = 0;
	while (*p < e && s < 64) {
		*x |= (uint64_t)(**p & 127) << s;
		if (!(*(*p)++ & 128))
			return 0;
		s += 7;
	}
	return -1;
}

struct geom {
	double *xy;
	int *ring;
	int nr, np, cp, cr;
};

static void
gadd(struct geom *g, double x, double y)
{
	if (g->np == g->cp) {
		g->cp = g->cp * 2 + 256;
		g->xy = realloc(g->xy, 2 * g->cp * sizeof *g->xy);
		if (!g->xy)
			die(EFAIL, "out of memory");
	}
	g->xy[2 * g->np] = x;
	g->xy[2 * g->np++ + 1] = y;
	g->ring[g->nr - 1]++;
}

static void
gring(struct geom *g)
{
	if (g->nr == g->cr) {
		g->cr = g->cr * 2 + 16;
		g->ring = realloc(g->ring, g->cr * sizeof *g->ring);
		if (!g->ring)
			die(EFAIL, "out of memory");
	}
	g->ring[g->nr++] = 0;
}

static void
gfree(struct geom *g)
{
	free(g->xy);
	free(g->ring);
	memset(g, 0, sizeof *g);
}

static int
decode(const struct rmap *m, const struct lvl *l, uint32_t f, struct geom *g)
{
	const unsigned char *q = m->p + l->fo + 32 * f, *p = m->p + g32(q + 24), *e = p + g32(q + 28);
	uint64_t nr, np, a, b;
	int64_t x, y;
	double k = l->q * E7;

	g->nr = g->np = 0;
	if (gvar(&p, e, &nr) || nr > (uint64_t)(e - p))
		return -1;
	while (nr--) {
		if (gvar(&p, e, &np) || np > (uint64_t)(e - p))
			return -1;
		gring(g);
		x = y = 0;
		while (np--) {
			if (gvar(&p, e, &a) || gvar(&p, e, &b))
				return -1;
			x += (int64_t)(a >> 1) ^ -(int64_t)(a & 1);
			y += (int64_t)(b >> 1) ^ -(int64_t)(b & 1);
			if (llabs(x) > 20000000000LL || llabs(y) > 20000000000LL)
				return -1;
			gadd(g, x * k, y * k);
		}
	}
	return 0;
}

struct feat {
	int cls, rank, kind;
	char *name;
	struct geom g;
};

struct fset {
	struct feat *f;
	int n, cap;
	long badpt, badfeat, skipped;
};

static struct feat *
fnew(struct fset *s)
{
	if (s->n == s->cap) {
		s->cap = s->cap * 2 + 256;
		s->f = realloc(s->f, s->cap * sizeof *s->f);
		if (!s->f)
			die(EFAIL, "out of memory");
	}
	memset(&s->f[s->n], 0, sizeof *s->f);
	s->f[s->n].rank = 5;
	return &s->f[s->n++];
}

static int
gpoint(struct fset *s, struct geom *g, double lo, double la)
{
	double pl;

	if (!(fabs(la) <= 90) || !(fabs(lo) <= 180.0000001)) {
		s->badpt++;
		return -1;
	}
	if (g->ring[g->nr - 1]) {
		pl = g->xy[2 * g->np - 2];
		while (lo - pl > 180)
			lo -= 360;
		while (lo - pl < -180)
			lo += 360;
	}
	gadd(g, lo, la);
	return 0;
}

struct js {
	const char *p, *e, *err;
	int depth;
};

static void
jws(struct js *j)
{
	while (j->p < j->e && (*j->p == ' ' || *j->p == '\n' || *j->p == '\t' || *j->p == '\r'))
		j->p++;
}

static int
jch(struct js *j, char c)
{
	jws(j);
	if (j->p < j->e && *j->p == c) {
		j->p++;
		return 1;
	}
	return 0;
}

static int
hex4(const char *p)
{
	int i, x = 0;

	for (i = 0; i < 4; i++) {
		int c = p[i];
		x = x * 16 + (c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -100000);
	}
	return x;
}

static int
jstr(struct js *j, char *o, int max)
{
	int n = 0, c;
	char u[4];

	if (!jch(j, '"')) {
		j->err = "expected a string";
		return -1;
	}
	while (j->p < j->e && *j->p != '"') {
		int l = 1;
		u[0] = *j->p++;
		if (u[0] == '\\') {
			if (j->p >= j->e)
				break;
			c = *j->p++;
			if (c == 'u') {
				if (j->e - j->p < 4 || (c = hex4(j->p)) < 0) {
					j->err = "bad escape";
					return -1;
				}
				j->p += 4;
				if (c >= 0xd800 && c < 0xdc00 && j->e - j->p >= 6 && j->p[0] == '\\' && j->p[1] == 'u' && hex4(j->p + 2) >= 0xdc00) {
					c = 0x10000 + ((c - 0xd800) << 10) + ((hex4(j->p + 2) - 0xdc00) & 1023);
					j->p += 6;
				}
				l = u8put(u, c ? c : '?');
			} else
				u[0] = c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c == 'b' || c == 'f' ? ' ' : c;
		}
		if (o && n + l < max) {
			memcpy(o + n, u, l);
			n += l;
		}
	}
	if (j->p >= j->e) {
		j->err = "unterminated string";
		return -1;
	}
	j->p++;
	if (o)
		o[n] = 0;
	return n;
}

static int
jnum(struct js *j, double *x)
{
	char b[64], *e;
	int n = 0;

	jws(j);
	while (j->p < j->e && n < 63 && strchr("+-.eE0123456789", *j->p) && *j->p)
		b[n++] = *j->p++;
	b[n] = 0;
	*x = strtod(b, &e);
	if (!n || *e) {
		j->err = "bad number";
		return -1;
	}
	return 0;
}

static int
jskip(struct js *j)
{
	int c;

	if (++j->depth > 64) {
		j->err = "nested too deeply";
		return -1;
	}
	jws(j);
	c = j->p < j->e ? *j->p : 0;
	if (c == '"') {
		if (jstr(j, 0, 0) < 0)
			return -1;
	} else if (c == '{' || c == '[') {
		j->p++;
		if (!jch(j, c == '{' ? '}' : ']'))
			for (;;) {
				if (c == '{' && (jstr(j, 0, 0) < 0 || !jch(j, ':'))) {
					j->err = "bad object";
					return -1;
				}
				if (jskip(j))
					return -1;
				if (jch(j, ','))
					continue;
				if (jch(j, c == '{' ? '}' : ']'))
					break;
				j->err = "bad list";
				return -1;
			}
	} else {
		const char *s = j->p;
		while (j->p < j->e && !strchr(",]} \n\t\r", *j->p))
			j->p++;
		if (j->p == s) {
			j->err = "value missing";
			return -1;
		}
	}
	j->depth--;
	return 0;
}

static int
jcoord(struct js *j, struct fset *s, struct geom *g, int depth)
{
	double x, y, z;

	if (!jch(j, '[')) {
		j->err = "bad coordinates";
		return -1;
	}
	if (depth == 0) {
		if (jnum(j, &x) || !jch(j, ',') || jnum(j, &y)) {
			j->err = "bad position";
			return -1;
		}
		while (jch(j, ','))
			if (jnum(j, &z))
				return -1;
		gpoint(s, g, x, y);
	} else if (!jch(j, ']')) {
		do {
			if (depth >= 2)
				gring(g);
			if (depth > 2)
				g->nr--;
			if (jcoord(j, s, g, depth - 1))
				return -1;
		} while (jch(j, ','));
	} else
		return 0;
	if (!jch(j, ']')) {
		j->err = "bad coordinates";
		return -1;
	}
	return 0;
}

static void jgeom(struct js *j, struct fset *s, int c, int rank, const char *name);

static void
jgeom(struct js *j, struct fset *s, int c, int rank, const char *name)
{
	static const struct { const char *n; int kind, depth; } ty[] = {
		{"Point", 0, 0}, {"MultiPoint", 0, 1}, {"LineString", 1, 1}, {"MultiLineString", 1, 2}, {"Polygon", 2, 2}, {"MultiPolygon", 2, 3}
	};
	char k[32], t[32] = "";
	const char *co = 0, *ge = 0, *save;
	struct feat *f;
	int i, n, w;

	if (++j->depth > 32 || !jch(j, '{')) {
		j->err = j->err ? j->err : "bad geometry";
		return;
	}
	if (!jch(j, '}'))
		do {
			if (jstr(j, k, sizeof k) < 0 || !jch(j, ':')) {
				j->err = "bad geometry";
				return;
			}
			jws(j);
			if (!strcmp(k, "type")) {
				if (jstr(j, t, sizeof t) < 0)
					return;
				continue;
			}
			if (!strcmp(k, "coordinates"))
				co = j->p;
			if (!strcmp(k, "geometries"))
				ge = j->p;
			if (jskip(j))
				return;
		} while (jch(j, ','));
	if (j->p[-1] != '}' && !jch(j, '}')) {
		j->err = "bad geometry";
		return;
	}
	save = j->p;
	if (ge && !strcmp(t, "GeometryCollection")) {
		j->p = ge;
		if (jch(j, '[') && !jch(j, ']'))
			do
				jgeom(j, s, c, rank, name);
			while (!j->err && jch(j, ','));
	} else if (co) {
		for (i = 0; i < LEN(ty) && strcmp(ty[i].n, t); i++)
			;
		if (i == LEN(ty)) {
			s->badfeat++;
			j->depth--;
			return;
		}
		f = fnew(s);
		f->cls = c;
		f->rank = rank;
		f->kind = ty[i].kind;
		f->name = name && *name ? strdup(name) : 0;
		j->p = co;
		if (ty[i].depth < 2)
			gring(&f->g);
		if (jcoord(j, s, &f->g, ty[i].depth))
			return;
		for (n = w = 0; n < f->g.nr; n++)
			if (f->g.ring[n])
				f->g.ring[w++] = f->g.ring[n];
		f->g.nr = w;
		if (!f->g.np) {
			free(f->name);
			gfree(&f->g);
			s->n--;
			s->badfeat++;
		}
	}
	if (!j->err)
		j->p = save;
	j->depth--;
}

static void
jfeat(struct js *j, struct fset *s, int c)
{
	char k[64], t[32] = "", name[256] = "", v[64];
	const char *g = 0, *fs = 0, *save, *body = j->p;
	int rank = 5, got = 0;
	double x;

	if (++j->depth > 32 || !jch(j, '{')) {
		j->err = "expected an object";
		return;
	}
	if (!jch(j, '}')) {
		do {
			if (jstr(j, k, sizeof k) < 0 || !jch(j, ':')) {
				j->err = "bad object";
				return;
			}
			jws(j);
			if (!strcmp(k, "type")) {
				if (jstr(j, t, sizeof t) < 0)
					return;
			} else if (!strcmp(k, "properties") && j->p < j->e && *j->p == '{') {
				j->p++;
				if (!jch(j, '}')) {
					do {
						if (jstr(j, k, sizeof k) < 0 || !jch(j, ':')) {
							j->err = "bad properties";
							return;
						}
						jws(j);
						if ((!strcmp(k, "name") || !strcmp(k, "NAME")) && j->p < j->e && *j->p == '"') {
							if (jstr(j, name, sizeof name) < 0)
								return;
						} else if ((!strcmp(k, "scalerank") || !strcmp(k, "SCALERANK") || !strcmp(k, "rank")) && j->p < j->e && strchr("0123456789.", *j->p)) {
							if (jnum(j, &x))
								return;
							rank = x < 0 ? 0 : x > 255 ? 255 : (int)x;
						} else if (!strcmp(k, "class") && j->p < j->e && *j->p == '"') {
							int i;
							if (jstr(j, v, sizeof v) < 0)
								return;
							for (i = 0; i < NCLS; i++)
								if (!strcmp(cls[i], v))
									c = i;
						} else if (jskip(j))
							return;
					} while (jch(j, ','));
					if (!jch(j, '}')) {
						j->err = "bad properties";
						return;
					}
				}
			} else {
				if (!strcmp(k, "geometry"))
					g = j->p;
				if (!strcmp(k, "features"))
					fs = j->p;
				if (!strcmp(k, "coordinates") || !strcmp(k, "geometries"))
					got = 1;
				if (jskip(j))
					return;
			}
		} while (jch(j, ','));
		if (!jch(j, '}')) {
			j->err = "bad object";
			return;
		}
	}
	save = j->p;
	if (fs) {
		j->p = fs;
		if (jch(j, '[') && !jch(j, ']'))
			do
				jfeat(j, s, c);
			while (!j->err && jch(j, ','));
	} else if (g && *g == '{') {
		j->p = g;
		jgeom(j, s, c, rank, name);
	} else if (got) {
		j->p = body;
		jgeom(j, s, c, rank, name);
	} else
		s->badfeat++;
	if (!j->err)
		j->p = save;
	j->depth--;
}

static char *
slurp(const char *path, size_t *n)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	struct stat st;
	char *p;

	if (fd < 0 || fstat(fd, &st))
		die(EFAIL, "%s: %s", path, strerror(errno));
	if (!S_ISREG(st.st_mode) || !st.st_size)
		die(EFAIL, "%s: not a file with content", path);
	*n = st.st_size;
	p = mmap(0, *n, PROT_READ, MAP_PRIVATE, fd, 0);
	close(fd);
	if (p == MAP_FAILED)
		die(EFAIL, "%s: %s", path, strerror(errno));
	return p;
}

static void
rdjson(struct fset *s, const char *path, int c)
{
	struct js j;
	size_t n;
	char *p = slurp(path, &n);

	memset(&j, 0, sizeof j);
	j.p = p;
	j.e = p + n;
	if (n > 3 && !memcmp(p, "\357\273\277", 3))
		j.p += 3;
	jfeat(&j, s, c);
	jws(&j);
	if (!j.err && j.p != j.e)
		j.err = "text after the end";
	if (j.err)
		die(EFAIL, "%s: %s at byte %ld", path, j.err, (long)(j.p - p));
	munmap(p, n);
}

struct node {
	int64_t id;
	int32_t la, lo;
};

static int
ncmp(const void *a, const void *b)
{
	const struct node *x = a, *y = b;

	return (x->id > y->id) - (x->id < y->id);
}

static int
xattr_(const char *t, const char *e, const char *a, char *o, size_t n)
{
	size_t l = strlen(a), k = 0;
	const char *p;
	char q;

	for (p = t; p + l + 2 < e; p++) {
		if (*p == '"' || *p == '\'') {
			for (q = *p++; p < e && *p != q; p++)
				;
			continue;
		}
		if ((*p != ' ' && *p != '\n' && *p != '\t') || memcmp(p + 1, a, l) || p[l + 1] != '=' || p + l + 2 >= e)
			continue;
		q = p[l + 2];
		if (q != '"' && q != '\'')
			continue;
		for (p += l + 3; p < e && *p != q && k + 5 < n; ) {
			static const struct { const char *s; char c; } en[] = {{"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&apos;", '\''}, {"&#39;", '\''}};
			int i;
			for (i = 0; *p == '&' && i < LEN(en); i++)
				if ((size_t)(e - p) > strlen(en[i].s) && !memcmp(p, en[i].s, strlen(en[i].s)))
					break;
			if (*p == '&' && i < LEN(en)) {
				o[k++] = en[i].c;
				p += strlen(en[i].s);
			} else
				o[k++] = *p++;
		}
		o[k] = 0;
		return 1;
	}
	return 0;
}

static void
rdosm(struct fset *s, const char *path)
{
	size_t n, cap = 0, nn = 0, nr = 0, i;
	char *p = slurp(path, &n), *e = p + n, *q, *t, k[64], v[256], a[64], b[64], name[256];
	struct node *nd = 0, key, *f;
	int64_t *ref = xalloc(65536 * sizeof *ref);
	int in = 0, c, rank, area, sorted = 1, nm, rel = 0, isn = 0, rk = 5;
	struct feat *w;

	name[0] = 0;
	c = -1;
	rank = 5;
	area = nm = 0;
	for (q = p; q < e && (q = memchr(q, '<', e - q)); q = t + 1) {
		if (e - q > 4 && !memcmp(q, "<!--", 4)) {
			t = memmem(q, e - q, "-->", 3);
			if (!t)
				break;
			t += 2;
			continue;
		}
		for (t = q; t < e && *t != '>'; t++)
			if (*t == '"' || *t == '\'') {
				char z = *t;
				for (t++; t < e && *t != z; t++)
					;
			}
		if (t >= e)
			break;
		if (!strncmp(q, "<node ", 6)) {
			if (!xattr_(q + 5, t, "id", k, sizeof k) || !xattr_(q + 5, t, "lat", a, sizeof a) || !xattr_(q + 5, t, "lon", b, sizeof b) || !(fabs(atof(a)) <= 90) || !(fabs(atof(b)) <= 180)) {
				s->badpt++;
				continue;
			}
			if (nn == cap) {
				cap = cap * 2 + 65536;
				nd = realloc(nd, cap * sizeof *nd);
				if (!nd)
					die(EFAIL, "out of memory");
			}
			nd[nn].id = strtoll(k, 0, 10);
			nd[nn].la = (int32_t)lround(atof(a) * 1e7);
			nd[nn].lo = (int32_t)lround(atof(b) * 1e7);
			if (nn && nd[nn].id < nd[nn - 1].id)
				sorted = 0;
			nn++;
			isn = t[-1] != '/';
			name[0] = 0;
			c = -1;
			rk = 5;
		} else if (!strncmp(q, "</node", 6)) {
			if (isn && c == CPLACE && name[0]) {
				w = fnew(s);
				w->cls = CPLACE;
				w->rank = rk;
				w->name = strdup(name);
				gring(&w->g);
				gadd(&w->g, nd[nn - 1].lo * E7, nd[nn - 1].la * E7);
			}
			isn = 0;
		} else if (!strncmp(q, "<way ", 5)) {
			if (!sorted) {
				qsort(nd, nn, sizeof *nd, ncmp);
				sorted = 1;
			}
			in = t[-1] != '/';
			nr = 0;
			c = -1;
			rank = 5;
			area = 0;
			name[0] = 0;
		} else if (in && !strncmp(q, "<nd ", 4)) {
			if (nr < 65536 && xattr_(q + 3, t, "ref", k, sizeof k))
				ref[nr++] = strtoll(k, 0, 10);
		} else if ((in || isn) && !strncmp(q, "<tag ", 5) && xattr_(q + 4, t, "k", k, sizeof k) && xattr_(q + 4, t, "v", v, sizeof v)) {
			if (!strcmp(k, "name"))
				scpy(name, v, sizeof name);
			else if (isn && !strcmp(k, "place")) {
				c = CPLACE;
				rk = !strcmp(v, "city") ? 1 : !strcmp(v, "town") ? 3 : !strcmp(v, "village") || !strcmp(v, "suburb") ? 5 : 7;
			} else if (!in)
				;
			else if (!strcmp(k, "highway")) {
				c = CROAD;
				rank = !strncmp(v, "motorway", 8) || !strncmp(v, "trunk", 5) ? 1 : !strncmp(v, "primary", 7) ? 2 : !strncmp(v, "secondary", 9) ? 3 : !strncmp(v, "tertiary", 8) ? 4 : !strcmp(v, "residential") || !strcmp(v, "unclassified") ? 6 : 8;
			} else if (!strcmp(k, "railway") && c < 0)
				c = CRAIL;
			else if (!strcmp(k, "waterway")) {
				c = CRIVER;
				rank = !strcmp(v, "river") ? 2 : 6;
			} else if (!strcmp(k, "natural") && !strcmp(v, "coastline"))
				c = CCOAST;
			else if (!strcmp(k, "natural") && !strcmp(v, "water")) {
				c = CLAKE;
				area = 1;
			} else if (!strcmp(k, "building") && c < 0) {
				c = CBUILD;
				area = 1;
				rank = 9;
			} else if (!strcmp(k, "boundary") && !strcmp(v, "administrative") && c < 0)
				c = CBORDER;
		} else if (!strncmp(q, "</way", 5)) {
			in = 0;
			if (c < 0 || nr < 2)
				continue;
			w = fnew(s);
			w->cls = c;
			w->rank = rank;
			w->kind = area && ref[0] == ref[nr - 1] ? 2 : 1;
			w->name = name[0] ? strdup(name) : 0;
			gring(&w->g);
			for (i = 0; i < nr; i++) {
				key.id = ref[i];
				f = nn ? bsearch(&key, nd, nn, sizeof *nd, ncmp) : 0;
				if (f)
					gpoint(s, &w->g, f->lo * E7, f->la * E7);
				else
					s->skipped++;
			}
			if (w->g.np < 2) {
				free(w->name);
				gfree(&w->g);
				s->n--;
				s->badfeat++;
			}
		} else if (!strncmp(q, "<relation ", 10))
			rel++;
	}
	if (!nn)
		die(EFAIL, "%s: no OpenStreetMap nodes", path);
	if (rel)
		warn("%s: %d relations skipped", path, rel);
	free(nd);
	free(ref);
	munmap(p, n);
}

static void
dp(const double *p, unsigned char *keep, int a, int b, double tol)
{
	int *st = xalloc(2 * (b - a + 2) * sizeof *st), n = 0, i, m;
	double dx, dy, l, t, x, y, d, best;

	st[n++] = a;
	st[n++] = b;
	keep[a] = keep[b] = 1;
	while (n) {
		b = st[--n];
		a = st[--n];
		dx = p[2 * b] - p[2 * a];
		dy = p[2 * b + 1] - p[2 * a + 1];
		l = dx * dx + dy * dy;
		best = -1;
		m = a;
		for (i = a + 1; i < b; i++) {
			x = p[2 * i] - p[2 * a];
			y = p[2 * i + 1] - p[2 * a + 1];
			t = l > 0 ? (x * dx + y * dy) / l : 0;
			t = t < 0 ? 0 : t > 1 ? 1 : t;
			d = (x - t * dx) * (x - t * dx) + (y - t * dy) * (y - t * dy);
			if (d > best) {
				best = d;
				m = i;
			}
		}
		if (best > tol * tol) {
			keep[m] = 1;
			st[n++] = a;
			st[n++] = m;
			st[n++] = m;
			st[n++] = b;
		}
	}
	free(st);
}

static int
fcmp(const void *a, const void *b)
{
	const struct feat *x = a, *y = b;

	return x->cls != y->cls ? x->cls - y->cls : x->rank - y->rank;
}

static int
gbuild(int argc, char **argv)
{
	struct fset s;
	struct buf o, str, lv[8], fe, ge, ix;
	const char *out = 0, *src = "", *lic = "", *att = "";
	double tol[8] = {0, 0.01, 0.05, 0.25};
	int nt = 4, c, i, j, k, r, osm = 0;
	double w = 1e9, so = 1e9, ea = -1e9, no = -1e9;
	char *e;
	FILE *f;

	memset(&s, 0, sizeof s);
	memset(&o, 0, sizeof o);
	memset(&str, 0, sizeof str);
	memset(lv, 0, sizeof lv);
	while ((c = getopt(argc, argv, "o:S:L:A:t:h")) != -1)
		switch (c) {
		case 'o': out = optarg; break;
		case 'S': src = optarg; break;
		case 'L': lic = optarg; break;
		case 'A': att = optarg; break;
		case 't':
			for (nt = 0, e = strtok(optarg, ","); e && nt < 8; e = strtok(0, ","))
				tol[nt++] = num(e);
			for (i = 0; i < nt; i++)
				if (!(tol[i] >= 0 && tol[i] < 10) || (i && tol[i] <= tol[i - 1]))
					die(EUSE, "tolerances must increase");
			break;
		default: return EUSE;
		}
	if (!out || optind == argc || !nt)
		return EUSE;
	for (i = optind; i < argc; i++) {
		e = strchr(argv[i], '=');
		if (!e)
			return EUSE;
		*e++ = 0;
		if (!strcmp(argv[i], "osm")) {
			rdosm(&s, e);
			osm = 1;
			continue;
		}
		for (k = 0; k < NCLS && strcmp(cls[k], argv[i]); k++)
			;
		if (k == NCLS)
			die(EUSE, "unknown class %s", argv[i]);
		rdjson(&s, e, k);
	}
	if (osm) {
		lic = *lic ? lic : "ODbL 1.0";
		att = *att ? att : "(c) OpenStreetMap contributors";
	}
	if (s.badpt || s.badfeat || s.skipped)
		warn("%ld invalid positions, %ld unusable features, %ld references to missing nodes", s.badpt, s.badfeat, s.skipped);
	if (!s.n)
		die(EFAIL, "no features");
	qsort(s.f, s.n, sizeof *s.f, fcmp);
	for (i = 0; i < s.n; i++)
		for (j = 0; j < s.f[i].g.np; j++) {
			double x = s.f[i].g.xy[2 * j], y = s.f[i].g.xy[2 * j + 1];
			w = x < w ? x : w;
			ea = x > ea ? x : ea;
			so = y < so ? y : so;
			no = y > no ? y : no;
		}
	if (w < -214 || ea > 214) {
		w = w < -214 ? -214 : w;
		ea = ea > 214 ? 214 : ea;
	}
	bput(&str, src, strlen(src) + 1);
	bput(&str, lic, strlen(lic) + 1);
	bput(&str, att, strlen(att) + 1);
	bput(&o, "RMAP", 4);
	b16(&o, 1);
	b16(&o, nt);
	b32(&o, (uint32_t)(int32_t)floor(w / E7));
	b32(&o, (uint32_t)(int32_t)floor(so / E7));
	b32(&o, (uint32_t)(int32_t)ceil(ea / E7));
	b32(&o, (uint32_t)(int32_t)ceil(no / E7));
	b32(&o, 0);
	b32(&o, 0);
	for (i = 0; i < nt * 8; i++)
		b32(&o, 0);
	{
		uint32_t *lab = xalloc(s.n * sizeof *lab);
		for (i = 0; i < s.n; i++) {
			lab[i] = NONE;
			if (s.f[i].name) {
				lab[i] = str.n;
				bput(&str, s.f[i].name, strlen(s.f[i].name) + 1);
			}
		}
		for (k = 0; k < nt; k++) {
			uint32_t q = (uint32_t)(tol[k] / 4 / E7), nf = 0, go, *cnt, nx, ny, t;
			int32_t *bb;
			unsigned char *h = o.p + 32 + 32 * k;
			q = q < 1 ? 1 : q;
			memset(&fe, 0, sizeof fe);
			memset(&ge, 0, sizeof ge);
			memset(&ix, 0, sizeof ix);
			go = o.n;
			bb = xalloc((size_t)s.n * 4 * sizeof *bb);
			for (i = 0; i < s.n; i++) {
				struct geom *g = &s.f[i].g;
				struct buf gb;
				int parts = 0, at = 0;
				double fw = 1e9, fs = 1e9, fe_ = -1e9, fn = -1e9;
				memset(&gb, 0, sizeof gb);
				for (r = 0; r < g->nr; at += g->ring[r++]) {
					int n = g->ring[r], m = 0;
					const double *p = g->xy + 2 * at;
					unsigned char *keep = xalloc(n + 1);
					int64_t px = 0, py = 0;
					double rw = 1e9, rs = 1e9, re = -1e9, rn = -1e9;
					if (s.f[i].kind == 0 || tol[k] == 0)
						memset(keep, 1, n);
					else if (s.f[i].kind == 2 && n > 3) {
						int far = 0;
						double best = -1, d;
						for (j = 0; j < n; j++) {
							d = (p[2 * j] - p[0]) * (p[2 * j] - p[0]) + (p[2 * j + 1] - p[1]) * (p[2 * j + 1] - p[1]);
							if (d > best) {
								best = d;
								far = j;
							}
						}
						if (far > 0)
							dp(p, keep, 0, far, tol[k]);
						if (far < n - 1)
							dp(p, keep, far, n - 1, tol[k]);
					} else
						dp(p, keep, 0, n - 1, tol[k]);
					for (j = 0; j < n; j++) {
						m += keep[j];
						rw = p[2 * j] < rw ? p[2 * j] : rw;
						re = p[2 * j] > re ? p[2 * j] : re;
						rs = p[2 * j + 1] < rs ? p[2 * j + 1] : rs;
						rn = p[2 * j + 1] > rn ? p[2 * j + 1] : rn;
					}
					if ((s.f[i].kind && tol[k] > 0 && re - rw < tol[k] && rn - rs < tol[k]) || (s.f[i].kind == 2 && m < 3) || (s.f[i].kind == 1 && m < 2)) {
						free(keep);
						continue;
					}
					parts++;
					bvar(&gb, m);
					for (j = 0; j < n; j++)
						if (keep[j]) {
							int64_t x = llround(p[2 * j] / E7 / q), y = llround(p[2 * j + 1] / E7 / q);
							bvar(&gb, (uint64_t)(x - px) << 1 ^ (uint64_t)((x - px) >> 63));
							bvar(&gb, (uint64_t)(y - py) << 1 ^ (uint64_t)((y - py) >> 63));
							px = x;
							py = y;
						}
					free(keep);
					fw = rw < fw ? rw : fw;
					fe_ = re > fe_ ? re : fe_;
					fs = rs < fs ? rs : fs;
					fn = rn > fn ? rn : fn;
				}
				if (parts) {
					struct buf hd;
					unsigned char b4[4];
					memset(&hd, 0, sizeof hd);
					bvar(&hd, parts);
					b4[0] = s.f[i].cls;
					b4[1] = s.f[i].rank;
					b4[2] = s.f[i].kind;
					b4[3] = 0;
					bput(&fe, b4, 4);
					b32(&fe, lab[i]);
					bb[4 * nf] = (int32_t)floor((fw < -214 ? -214 : fw) / E7);
					bb[4 * nf + 1] = (int32_t)floor(fs / E7);
					bb[4 * nf + 2] = (int32_t)ceil((fe_ > 214 ? 214 : fe_) / E7);
					bb[4 * nf + 3] = (int32_t)ceil(fn / E7);
					for (j = 0; j < 4; j++)
						b32(&fe, (uint32_t)bb[4 * nf + j]);
					b32(&fe, go + ge.n);
					b32(&fe, hd.n + gb.n);
					bput(&ge, hd.p, hd.n);
					bput(&ge, gb.p, gb.n);
					free(hd.p);
					nf++;
				}
				free(gb.p);
			}
			nx = ny = (uint32_t)sqrt(nf / 8.0) + 1;
			nx = ny = nx > 64 ? 64 : nx;
			cnt = xalloc((nx * ny + 1) * sizeof *cnt);
			for (r = 0; r < 2; r++) {
				uint32_t *pos = 0, *lst = 0, x, y;
				if (r) {
					for (t = 0, i = 0; i <= (int)(nx * ny); i++) {
						uint32_t z = cnt[i];
						cnt[i] = t;
						t += z;
					}
					for (i = 0; i <= (int)(nx * ny); i++)
						b32(&ix, cnt[i]);
					pos = xalloc((nx * ny + 1) * sizeof *pos);
					memcpy(pos, cnt, (nx * ny + 1) * sizeof *pos);
					lst = xalloc((t + 1) * sizeof *lst);
				}
				for (i = 0; i < (int)nf; i++) {
					double gw = (ea - w) / nx, gh = (no - so) / ny;
					int x0 = gw > 0 ? (int)((bb[4 * i] * E7 - w) / gw) : 0, x1 = gw > 0 ? (int)((bb[4 * i + 2] * E7 - w) / gw) : 0;
					int y0 = gh > 0 ? (int)((bb[4 * i + 1] * E7 - so) / gh) : 0, y1 = gh > 0 ? (int)((bb[4 * i + 3] * E7 - so) / gh) : 0;
					x0 = x0 < 0 ? 0 : x0 >= (int)nx ? (int)nx - 1 : x0;
					y0 = y0 < 0 ? 0 : y0 >= (int)ny ? (int)ny - 1 : y0;
					x1 = x1 >= (int)nx ? (int)nx - 1 : x1 < x0 ? x0 : x1;
					y1 = y1 >= (int)ny ? (int)ny - 1 : y1 < y0 ? y0 : y1;
					for (y = y0; y <= (uint32_t)y1; y++)
						for (x = x0; x <= (uint32_t)x1; x++) {
							if (r)
								lst[pos[y * nx + x]++] = i;
							else
								cnt[y * nx + x]++;
						}
				}
				if (r) {
					for (i = 0; i < (int)t; i++)
						b32(&ix, lst[i]);
					free(pos);
					free(lst);
				}
			}
			t = cnt[nx * ny];
			bput(&o, ge.p, ge.n);
			memset(&lv[0], 0, sizeof lv[0]);
			b32(&lv[0], (uint32_t)(tol[k] / E7 + 0.5));
			b32(&lv[0], q);
			b32(&lv[0], nf);
			b32(&lv[0], o.n);
			bput(&o, fe.p, fe.n);
			b16(&lv[0], nx);
			b16(&lv[0], ny);
			b32(&lv[0], o.n);
			b32(&lv[0], t);
			b32(&lv[0], 0);
			bput(&o, ix.p, ix.n);
			h = o.p + 32 + 32 * k;
			memcpy(h, lv[0].p, 32);
			free(lv[0].p);
			free(cnt);
			free(bb);
			free(fe.p);
			free(ge.p);
			free(ix.p);
		}
		free(lab);
	}
	{
		struct buf t;
		memset(&t, 0, sizeof t);
		b32(&t, o.n);
		b32(&t, str.n);
		memcpy(o.p + 24, t.p, 8);
		free(t.p);
	}
	bput(&o, str.p, str.n);
	f = fopen(out, "wb");
	if (!f || fwrite(o.p, 1, o.n, f) != o.n || fclose(f))
		die(EFAIL, "%s: %s", out, strerror(errno));
	warn("%s: %d features, %lu bytes", out, s.n, (unsigned long)o.n);
	return EOK;
}

static void
jout(const char *s)
{
	putchar('"');
	for (; *s; s++)
		if (*s == '"' || *s == '\\')
			printf("\\%c", *s);
		else if ((unsigned char)*s < 32)
			printf("\\u%04x", (unsigned char)*s);
		else
			putchar(*s);
	putchar('"');
}

static const char hgeo[] =
	"usage: radscope geo build -o out.rmap [-S source] [-L licence] [-A attribution]\n"
	"                    [-t tolerances] class=file.geojson ... osm=file.osm\n"
	"       radscope geo info file.rmap\n"
	"       radscope geo dump [-l level] file.rmap\n"
	"compile GeoJSON or OpenStreetMap XML into a basemap, describe one, or write it as\n"
	"GeoJSON; classes: land lake river coast border road rail building place other;\n"
	"tolerances are degrees, default 0,0.01,0.05,0.25; the format is in doc/map.md\n"
	"       radscope geo proj equi|merc|local lat0,lon0 lat,lon\n"
	"print x and y in metres and the position recovered from them\n";

int
cgeo(int argc, char **argv)
{
	struct rmap m;
	struct geom g;
	const char *e;
	uint32_t i;
	int k, c, lv = 0, n[NCLS];
	double a, b, x, y, la, lo;

	if (cmdhelp(argc, argv, hgeo))
		return EOK;
	if (argc < 2)
		usage(hgeo);
	argv++;
	argc--;
	if (!strcmp(argv[0], "build")) {
		optind = 1;
		k = gbuild(argc, argv);
		if (k == EUSE)
			usage(hgeo);
		return k;
	}
	if (!strcmp(argv[0], "proj") && argc == 4) {
		for (k = 0; k < 3 && strcmp(pnames[k], argv[1]); k++)
			;
		if (k == 3 || sscanf(argv[2], "%lf,%lf", &a, &b) != 2 || sscanf(argv[3], "%lf,%lf", &la, &lo) != 2)
			usage(hgeo);
		if (fwd(k, a, b, la, lo, &x, &y))
			die(EFAIL, "not representable");
		printf("%.4f\t%.4f", x, y);
		if (inv(k, a, b, x, y, &la, &lo))
			die(EFAIL, "not invertible");
		printf("\t%.9f\t%.9f\n", la, lo);
		return fin();
	}
	optind = 1;
	while ((c = getopt(argc, argv, "l:h")) != -1)
		switch (c) {
		case 'l': lv = (int)inum(optarg); break;
		default: usage(hgeo);
		}
	if (optind != argc - 1 || (strcmp(argv[0], "info") && strcmp(argv[0], "dump")))
		usage(hgeo);
	e = rmopen(&m, argv[optind]);
	if (e)
		die(EFAIL, "%s: %s", argv[optind], e);
	memset(&g, 0, sizeof g);
	if (argv[0][0] == 'i') {
		printf("source\t%s\nlicence\t%s\nattribution\t%s\nbytes\t%lu\n", m.meta[0], m.meta[1], m.meta[2], (unsigned long)m.n);
		printf("bounds\t%.7f,%.7f,%.7f,%.7f\n", m.b[0] * E7, m.b[1] * E7, m.b[2] * E7, m.b[3] * E7);
		for (k = 0; k < m.nl; k++) {
			long pts = 0;
			memset(n, 0, sizeof n);
			for (i = 0; i < m.l[k].nf; i++) {
				if (decode(&m, &m.l[k], i, &g))
					die(EFAIL, "damaged geometry");
				pts += g.np;
				n[m.p[m.l[k].fo + 32 * i]]++;
			}
			printf("level\t%d\ttolerance %g deg\t%u features\t%ld points\tindex %ux%u", k, m.l[k].tol * E7, m.l[k].nf, pts, m.l[k].nx, m.l[k].ny);
			for (c = 0; c < NCLS; c++)
				if (n[c])
					printf("\t%s %d", cls[c], n[c]);
			putchar('\n');
		}
	} else {
		static const char *ty[] = {"MultiPoint", "MultiLineString", "Polygon"};
		if (lv < 0 || lv >= m.nl)
			die(EUSE, "no such level");
		fputs("{\"type\":\"FeatureCollection\",\"features\":[", stdout);
		for (i = 0; i < m.l[lv].nf; i++) {
			const unsigned char *q = m.p + m.l[lv].fo + 32 * i;
			int r, j, at = 0;
			if (decode(&m, &m.l[lv], i, &g))
				die(EFAIL, "damaged geometry");
			printf("%s\n{\"type\":\"Feature\",\"properties\":{\"class\":\"%s\",\"rank\":%d", i ? "," : "", cls[q[0]], q[1]);
			if (g32(q + 4) != NONE) {
				fputs(",\"name\":", stdout);
				jout(m.str + g32(q + 4));
			}
			printf("},\"geometry\":{\"type\":\"%s\",\"coordinates\":[", ty[q[2]]);
			for (r = 0; r < g.nr; r++) {
				printf("%s%s", r ? "," : "", q[2] ? "[" : "");
				for (j = 0; j < g.ring[r]; j++, at++) {
					x = g.xy[2 * at];
					x = x > 180 ? x - 360 : x < -180 ? x + 360 : x;
					printf("%s[%.7f,%.7f]", j ? "," : "", x, g.xy[2 * at + 1]);
				}
				if (q[2])
					putchar(']');
			}
			fputs("]}}", stdout);
		}
		fputs("\n]}\n", stdout);
	}
	gfree(&g);
	rmclose(&m);
	return fin();
}

#define DAYS 16
#define NCELL 65536
#define QMAX 4096
#define FIXM 4096
struct gc {
	int64_t row, col, n, us;
	int used, nd, chg;
	struct { int32_t day; int64_t n, us; } d[DAYS];
	int days;
};

struct fix {
	int64_t t;
	double la, lo, h;
};

static uint32_t
hcell(int64_t r, int64_t c)
{
	uint64_t h = (uint64_t)r * 0x9e3779b97f4a7c15u ^ ((uint64_t)c * 0xc2b2ae3d27d4eb4fu + 0x165667b19e3779f9u);

	return (uint32_t)((h ^ h >> 29) * 0xbf58476d1ce4e5b9u >> 40);
}

static const char hcells[] =
	"usage: radscope cells [options] < stream\n"
	"give counts and time to map cells; the stream holds dpc and fix records\n"
	"  -s m        cell size, default 50\n"
	"  -b n:secs   background measured separately\n"
	"  -L secs     else learn it from this much data, default 3600\n"
	"  -c conf     confidence, default 0.95     -a alpha  of elevated, default 0.001\n"
	"  -p shape    of the gamma prior, default 1\n"
	"  -u m        position error per unit of HDOP, one standard deviation, default 5\n"
	"  -G secs     interpolate between fixes at most this far apart, default 5\n"
	"  -i secs     write changed cells at this interval, default 60, and at the end\n"
	"  -n, -g src  source of counts, of positions; default the first seen\n"
	"  -A          copy the input records too\n"
	"the rules are in doc/map.md\n";

enum { UNOFIX, UMOVED, UGPS, UFULL, NUNL };
static const char *unl[] = {"nofix", "moved", "gps", "full"};

struct cst {
	double size, conf, alpha, shape, uere;
	int64_t maxgap;
	struct gc *c;
	int nc;
	struct fix f[FIXM];
	int nf, hf;
	struct { int64_t t, n, us; } q[QMAX];
	int nq, hq;
	int64_t un[NUNL], uus[NUNL], pn[NUNL], pus[NUNL];
	struct base *b;
	int64_t bn, bus;
	char sn[32], sg[32];
};

static struct fix *
fat(struct cst *s, int i)
{
	return &s->f[(s->hf + i) % FIXM];
}

static int
posat(struct cst *s, double t, double *la, double *lo, double *h)
{
	int i;
	struct fix *a, *b;
	double k, d;

	for (i = s->nf - 1; i >= 0; i--)
		if (fat(s, i)->t <= t)
			break;
	if (i < 0)
		return -1;
	a = fat(s, i);
	if (isnan(a->la))
		return -1;
	if (a->t == t) {
		*la = a->la;
		*lo = a->lo;
		*h = a->h;
		return 0;
	}
	if (i + 1 >= s->nf)
		return -1;
	b = fat(s, i + 1);
	if (isnan(b->la) || b->t - a->t > s->maxgap)
		return -1;
	k = (t - a->t) / (double)(b->t - a->t);
	d = b->lo - a->lo;
	d = d > 180 ? d - 360 : d < -180 ? d + 360 : d;
	*la = a->la + k * (b->la - a->la);
	*lo = a->lo + k * d;
	*lo = *lo > 180 ? *lo - 360 : *lo < -180 ? *lo + 360 : *lo;
	*h = a->h > b->h ? a->h : b->h;
	return 0;
}

static void
bgrate(struct cst *s, int64_t *n, int64_t *us)
{
	*n = s->bn;
	*us = s->bus;
	if (!s->bus && s->b && s->b->st != BLEARN) {
		*n = s->b->n;
		*us = s->b->us;
	}
}

static int
place(struct cst *s, int64_t t, int64_t n, int64_t us)
{
	double te = (double)t, t0 = te - us / 1000.0, tm = (t0 + te) / 2, la, lo, h, a, b, x, u;
	int i;
	uint32_t k;
	int64_t row, col;
	int32_t day;
	struct gc *c;

	if (posat(s, tm, &la, &lo, &h) || posat(s, t0, &a, &b, &x))
		return UNOFIX;
	u = gdist(la, lo, a, b);
	if (posat(s, te, &a, &b, &x))
		return UNOFIX;
	x = gdist(la, lo, a, b);
	u = x > u ? x : u;
	for (i = 1; i < s->nf; i++) {
		struct fix *f = fat(s, i), *p = fat(s, i - 1);
		if (p->t >= te || f->t <= t0)
			continue;
		if (isnan(f->la) || isnan(p->la) || f->t - p->t > s->maxgap)
			return UNOFIX;
		if (f->t < te) {
			x = gdist(la, lo, f->la, f->lo);
			u = x > u ? x : u;
		}
	}
	if (u > s->size / 2)
		return UMOVED;
	if (2 * s->uere * h > s->size / 2)
		return UGPS;
	cellof(la, lo, s->size, &row, &col);
	for (k = hcell(row, col) % NCELL; s->c[k].used && (s->c[k].row != row || s->c[k].col != col); k = (k + 1) % NCELL)
		;
	c = &s->c[k];
	if (!c->used) {
		if (s->nc >= NCELL - 1)
			return UFULL;
		s->nc++;
		c->used = 1;
		c->row = row;
		c->col = col;
	}
	c->n += n;
	c->us += us;
	c->chg = 1;
	day = (int32_t)(t >= 0 ? t / 86400000 : -((-t + 86399999) / 86400000));
	for (i = 0; i < c->nd && c->d[i].day != day; i++)
		;
	if (i == c->nd) {
		c->days++;
		if (c->nd == DAYS) {
			memmove(c->d, c->d + 1, (DAYS - 1) * sizeof c->d[0]);
			i = --c->nd;
		}
		c->d[i].day = day;
		c->d[i].n = c->d[i].us = 0;
		c->nd++;
	}
	c->d[i].n += n;
	c->d[i].us += us;
	return -1;
}

static void
cellrec(struct cst *s, struct gc *c, int64_t t, const char *name, const char *in)
{
	int64_t bn, bus;
	const char *v;
	double r0, a, b, k = 6e7, g0 = NAN, gl = NAN, gh = NAN;
	char gs[96];
	int i, e = 0, q;

	bgrate(s, &bn, &bus);
	q = verdict(c->n, c->us, bn, bus, s->alpha);
	if (bus > 0 && bn > 0) {
		r0 = (double)bn / bus;
		a = s->shape + c->n;
		b = s->shape / r0 + c->us;
		g0 = k * a / b;
		gl = k * gaminv((1 - s->conf) / 2, a) / b;
		gh = k * gaminv((1 + s->conf) / 2, a) / b;
	}
	for (i = 0; i < c->nd; i++)
		e += verdict(c->d[i].n, c->d[i].us, bn, bus, s->alpha) == VEL;
	v = verds[q == VEL && e >= 2 ? VCONF : q];
	if (isnan(g0))
		strcpy(gs, "-\t-\t-");
	else
		snprintf(gs, sizeof gs, "%.3f\t%.3f\t%.3f", g0, gl, gh);
	put(t, name, "cell", "%lld\t%lld\t%.7f\t%.7f\t%g\t%lld\t%lld\t%d\t%.3f\t%.3f\t%.3f\t%s\t%s\t%s", (long long)c->row, (long long)c->col,
		celllat(c->row, s->size), celllon(c->row, c->col, s->size), s->size, (long long)c->n, (long long)c->us, c->days,
		k * c->n / c->us, k * plo(c->n, s->conf) / c->us, k * phi(c->n, s->conf) / c->us, gs, v, in);
}

static int
gccmp(const void *a, const void *b)
{
	const struct gc *x = *(struct gc *const *)a, *y = *(struct gc *const *)b;

	return x->row != y->row ? (x->row > y->row) - (x->row < y->row) : (x->col > y->col) - (x->col < y->col);
}

static void
cflush(struct cst *s, int64_t t, int all)
{
	struct gc **l = xalloc((s->nc + 1) * sizeof *l);
	int i, n = 0;
	char in[80];

	snprintf(in, sizeof in, "dpc:%s,fix:%s", s->sn[0] ? s->sn : "-", s->sg[0] ? s->sg : "-");
	for (i = 0; i < NCELL; i++)
		if (s->c[i].used && (all || s->c[i].chg)) {
			s->c[i].chg = 0;
			l[n++] = &s->c[i];
		}
	qsort(l, n, sizeof *l, gccmp);
	for (i = 0; i < n; i++)
		cellrec(s, l[i], t, "cells", in);
	for (i = 0; i < NUNL; i++)
		if (s->uus[i] != s->pus[i]) {
			put(t, "cells", "unloc", "%lld\t%lld\t%s\t%s", (long long)s->un[i], (long long)s->uus[i], unl[i], in);
			s->pn[i] = s->un[i];
			s->pus[i] = s->uus[i];
		}
	free(l);
}

static void
settle(struct cst *s, int64_t now, int fin_)
{
	int k;

	while (s->nq) {
		int64_t t = s->q[s->hq].t, n = s->q[s->hq].n, us = s->q[s->hq].us;
		if (!fin_ && s->nq < QMAX && now - t <= s->maxgap && !(s->nf && fat(s, s->nf - 1)->t >= t))
			break;
		k = place(s, t, n, us);
		if (k >= 0) {
			s->un[k] += n;
			s->uus[k] += us;
		}
		s->hq = (s->hq + 1) % QMAX;
		s->nq--;
	}
}

int
ccells(int argc, char **argv)
{
	static struct cst s;
	static struct lr l;
	static struct rec r;
	int c, all = 0;
	double L = 3600, iv = 60, x;
	int64_t next = NOTIME, t = NOTIME;
	char *e;

	if (cmdhelp(argc, argv, hcells))
		return EOK;
	s.size = 50;
	s.conf = 0.95;
	s.alpha = 0.001;
	s.shape = 1;
	s.uere = 5;
	s.maxgap = 5000;
	while ((c = getopt(argc, argv, "s:b:L:c:a:p:u:G:i:n:g:Ah")) != -1)
		switch (c) {
		case 's': s.size = num(optarg); break;
		case 'b':
			e = strchr(optarg, ':');
			if (!e)
				usage(hcells);
			*e = 0;
			s.bn = inum(optarg);
			s.bus = llround(num(e + 1) * 1e6);
			if (s.bn < 0 || s.bus <= 0)
				usage(hcells);
			break;
		case 'L': L = num(optarg); break;
		case 'c': s.conf = num(optarg); break;
		case 'a': s.alpha = num(optarg); break;
		case 'p': s.shape = num(optarg); break;
		case 'u': s.uere = num(optarg); break;
		case 'G': s.maxgap = llround(num(optarg) * 1000); break;
		case 'i': iv = num(optarg); break;
		case 'n': scpy(s.sn, optarg, sizeof s.sn); break;
		case 'g': scpy(s.sg, optarg, sizeof s.sg); break;
		case 'A': all = 1; break;
		default: usage(hcells);
		}
	if (optind != argc || !(s.size >= 1 && s.size <= 1e6) || !(s.conf > 0 && s.conf < 1) || !(s.alpha > 0 && s.alpha < 1) || !(s.shape > 0) || !(s.uere >= 0) || s.maxgap < 1 || !(iv > 0) || !(L > 0))
		usage(hcells);
	s.c = xalloc(NCELL * sizeof *s.c);
	s.b = xalloc(sizeof *s.b);
	baseinit(s.b, 60, L, 86400, 0.001);
	lrinit(&l, 0, 0);
	while (rnext(&l, &r) > 0) {
		t = r.t;
		if (next == NOTIME)
			next = t + llround(iv * 1000);
		if (all)
			rput(stdout, &r);
		if (riskey(&r, "fix")) {
			struct fix *f;
			if (!s.sg[0])
				scpy(s.sg, r.f[1], sizeof s.sg);
			if (!strcmp(s.sg, r.f[1])) {
				if (s.nf && fat(&s, s.nf - 1)->t >= r.t)
					s.nf--;
				if (s.nf == FIXM) {
					s.hf = (s.hf + 1) % FIXM;
					s.nf--;
				}
				f = fat(&s, s.nf++);
				f->t = r.t;
				f->la = rval(&r, "lat");
				f->lo = rval(&r, "lon");
				x = rval(&r, "hdop");
				f->h = x > 0 ? x : 2;
				if (!(fabs(f->la) <= 90) || !(fabs(f->lo) <= 180))
					f->la = f->lo = NAN;
			}
		} else if (riskey(&r, "dpc")) {
			int64_t n = rint64(&r, "n"), us = rint64(&r, "us");
			if (!s.sn[0])
				scpy(s.sn, r.f[1], sizeof s.sn);
			if (!strcmp(s.sn, r.f[1]) && n >= 0 && us > 0) {
				int i;
				if (s.nq == QMAX)
					settle(&s, t, 0);
				i = (s.hq + s.nq++) % QMAX;
				s.q[i].t = r.t;
				s.q[i].n = n;
				s.q[i].us = us;
				basefeed(s.b, n, us);
			}
		}
		settle(&s, t, 0);
		if (t >= next) {
			cflush(&s, t, 0);
			next = t + llround(iv * 1000);
		}
	}
	settle(&s, 0, 1);
	if (t != NOTIME)
		cflush(&s, t, 1);
	return fin();
}

struct xc {
	int64_t row, col, n, us;
	double size;
	int64_t t0, t1;
	int days, v, used;
	double cpm, lo, hi, gp, gl, gh;
};

struct zone {
	double la, lo, m;
};

static int
xccmp(const void *a, const void *b)
{
	const struct xc *x = a, *y = b;

	if (x->used != y->used)
		return y->used - x->used;
	if (x->size != y->size)
		return (x->size > y->size) - (x->size < y->size);
	return x->row != y->row ? (x->row > y->row) - (x->row < y->row) : (x->col > y->col) - (x->col < y->col);
}

static struct xc *
xfind(struct xc *c, int64_t row, int64_t col, double size, int *n)
{
	uint32_t k;

	for (k = hcell(row, col) % NCELL; c[k].used && (c[k].row != row || c[k].col != col || c[k].size != size); k = (k + 1) % NCELL)
		;
	if (!c[k].used) {
		if (*n >= NCELL - 1)
			die(EFAIL, "more than %d cells", NCELL - 1);
		(*n)++;
		c[k].used = 1;
		c[k].row = row;
		c[k].col = col;
		c[k].size = size;
		c[k].t0 = NOTIME;
	}
	return &c[k];
}

static double
near_(double la0, double lo0, double la1, double lo1, double la, double lo)
{
	double d;

	d = lo - (lo0 + lo1) / 2;
	lo = d > 180 ? lo - 360 : d < -180 ? lo + 360 : lo;
	return gdist(la, lo, la < la0 ? la0 : la > la1 ? la1 : la, lo < lo0 ? lo0 : lo > lo1 ? lo1 : lo);
}

static const char hexport[] =
	"usage: radscope export geojson [options] < stream\n"
	"write the newest state of each cell as GeoJSON (RFC 7946)\n"
	"  -m metres      merge into cells of this size; pulses and times are added\n"
	"  -b n:secs      background, for the verdicts of merged cells\n"
	"  -a alpha       of elevated in merged cells, default 0.001\n"
	"  -d n           decimals of coordinates, default 6\n"
	"  -T             leave out times and numbers of days\n"
	"  -x lat,lon,m   leave out what is closer than m to this point (repeatable)\n"
	"  -P             points instead of polygons\n"
	"  -t             include the track, which shows where you were and when\n"
	"nothing is sent anywhere; see the section on privacy in doc/map.md\n";

int
cexport(int argc, char **argv)
{
	static struct lr l;
	static struct rec r;
	struct xc *c, *m, *x;
	struct zone z[32];
	struct fix *f = 0;
	int k, i, j, n = 0, nm, nz = 0, dec = 6, nt = 0, pt = 0, tr = 0, nf = 0, cf = 0, first = 1, seg = 0;
	double merge = 0, alpha = 0.001, la0, lo0, la1, lo1, s;
	int64_t bn = 0, bus = 0, out = 0;
	char *e, a[32];
	const char *v;

	if (cmdhelp(argc, argv, hexport))
		return EOK;
	if (argc < 2 || strcmp(argv[1], "geojson"))
		usage(hexport);
	argv++;
	argc--;
	optind = 1;
	while ((k = getopt(argc, argv, "m:b:a:d:Tx:Pth")) != -1)
		switch (k) {
		case 'm': merge = num(optarg); if (!(merge >= 1 && merge <= 1e6)) usage(hexport); break;
		case 'b':
			e = strchr(optarg, ':');
			if (!e)
				usage(hexport);
			*e = 0;
			bn = inum(optarg);
			bus = llround(num(e + 1) * 1e6);
			break;
		case 'a': alpha = num(optarg); break;
		case 'd': dec = (int)inum(optarg); if (dec < 0 || dec > 9) usage(hexport); break;
		case 'T': nt = 1; break;
		case 'x':
			if (nz == LEN(z) || sscanf(optarg, "%lf,%lf,%lf", &z[nz].la, &z[nz].lo, &z[nz].m) != 3 || !(fabs(z[nz].la) <= 90) || !(fabs(z[nz].lo) <= 180) || !(z[nz].m > 0))
				usage(hexport);
			nz++;
			break;
		case 'P': pt = 1; break;
		case 't': tr = 1; break;
		default: usage(hexport);
		}
	if (optind != argc)
		usage(hexport);
	c = xalloc(NCELL * sizeof *c);
	lrinit(&l, 0, 0);
	while (rnext(&l, &r) > 0) {
		if (tr && riskey(&r, "fix")) {
			if (nf == cf) {
				cf = cf * 2 + 1024;
				f = realloc(f, cf * sizeof *f);
				if (!f)
					die(EFAIL, "out of memory");
			}
			f[nf].t = r.t;
			f[nf].la = rval(&r, "lat");
			f[nf].lo = rval(&r, "lon");
			f[nf++].h = rval(&r, "alt");
		}
		if (!riskey(&r, "cell"))
			continue;
		s = rval(&r, "size");
		if (!(s >= 1) || rint64(&r, "us") <= 0 || rint64(&r, "n") < 0)
			continue;
		x = xfind(c, rint64(&r, "row"), rint64(&r, "col"), s, &n);
		if (x->t0 == NOTIME)
			x->t0 = r.t;
		x->t1 = r.t;
		x->n = rint64(&r, "n");
		x->us = rint64(&r, "us");
		x->days = (int)rint64(&r, "days");
		x->cpm = rval(&r, "cpm");
		x->lo = rval(&r, "lo");
		x->hi = rval(&r, "hi");
		x->gp = rval(&r, "gp");
		x->gl = rval(&r, "gplo");
		x->gh = rval(&r, "gphi");
		v = rget(&r, "verdict");
		for (x->v = VINS, i = 0; v && i < 4; i++)
			if (!strcmp(verds[i], v))
				x->v = i;
	}
	for (i = 0; i < NCELL; i++)
		for (j = 0; c[i].used && j < nz; j++) {
			if (cellbox(c[i].row, c[i].col, c[i].size, &la0, &lo0, &la1, &lo1) || near_(la0, lo0, la1, lo1, z[j].la, z[j].lo) < z[j].m) {
				c[i].n = -1;
				out++;
				break;
			}
		}
	if (merge > 0) {
		m = xalloc(NCELL * sizeof *m);
		nm = 0;
		for (i = 0; i < NCELL; i++) {
			int64_t row, col;
			if (!c[i].used || c[i].n < 0)
				continue;
			if (c[i].size > merge)
				die(EUSE, "cells of %g m cannot be merged into %g m", c[i].size, merge);
			cellof(celllat(c[i].row, c[i].size), celllon(c[i].row, c[i].col, c[i].size), merge, &row, &col);
			x = xfind(m, row, col, merge, &nm);
			x->n += c[i].n;
			x->us += c[i].us;
			x->days = -1;
			if (x->t0 == NOTIME || c[i].t0 < x->t0)
				x->t0 = c[i].t0;
			if (c[i].t1 > x->t1)
				x->t1 = c[i].t1;
		}
		for (i = 0; i < NCELL; i++)
			if (m[i].used) {
				x = &m[i];
				x->cpm = 6e7 * x->n / x->us;
				x->lo = 6e7 * plo(x->n, 0.95) / x->us;
				x->hi = 6e7 * phi(x->n, 0.95) / x->us;
				x->gp = x->gl = x->gh = NAN;
				x->v = verdict(x->n, x->us, bn, bus, alpha);
			}
		free(c);
		c = m;
	}
	qsort(c, NCELL, sizeof *c, xccmp);
	printf("{\"type\":\"FeatureCollection\",\"features\":[");
	for (i = 0; i < NCELL && c[i].used; i++) {
		x = &c[i];
		if (x->n < 0 || cellbox(x->row, x->col, x->size, &la0, &lo0, &la1, &lo1))
			continue;
		if (merge > 0) {
			for (j = 0; j < nz && near_(la0, lo0, la1, lo1, z[j].la, z[j].lo) >= z[j].m; j++)
				;
			if (j < nz) {
				out++;
				continue;
			}
		}
		printf("%s\n{\"type\":\"Feature\",\"geometry\":", first ? "" : ",");
		first = 0;
		if (pt)
			printf("{\"type\":\"Point\",\"coordinates\":[%.*f,%.*f]}", dec, (lo0 + lo1) / 2, dec, (la0 + la1) / 2);
		else
			printf("{\"type\":\"Polygon\",\"coordinates\":[[[%.*f,%.*f],[%.*f,%.*f],[%.*f,%.*f],[%.*f,%.*f],[%.*f,%.*f]]]}", dec, lo0, dec, la0, dec, lo1, dec, la0, dec, lo1, dec, la1, dec, lo0, dec, la1, dec, lo0, dec, la0);
		printf(",\"properties\":{\"verdict\":\"%s\",\"pulses\":%lld,\"seconds\":%.3f,\"cpm\":%.3f,\"cpm_lo\":%.3f,\"cpm_hi\":%.3f,\"cell_m\":%g", verds[x->v], (long long)x->n, x->us / 1e6, x->cpm, x->lo, x->hi, x->size);
		if (isfinite(x->gp))
			printf(",\"gp_cpm\":%.3f,\"gp_lo\":%.3f,\"gp_hi\":%.3f", x->gp, x->gl, x->gh);
		if (!nt && x->days > 0)
			printf(",\"days\":%d", x->days);
		if (!nt)
			printf(",\"updated\":%s", tfmt(a, x->t1));
		printf("}}");
	}
	for (i = 0; i < nf; i++) {
		int ok = !isnan(f[i].la) && fabs(f[i].la) <= 90 && fabs(f[i].lo) <= 180;
		for (j = 0; ok && j < nz; j++)
			ok = gdist(f[i].la, f[i].lo, z[j].la, z[j].lo) >= z[j].m;
		if (ok && seg && fabs(f[i].lo - f[i - 1].lo) > 180)
			ok = 0;
		if (ok && !seg && i + 1 < nf && !isnan(f[i + 1].la) && fabs(f[i + 1].lo - f[i].lo) <= 180) {
			for (j = 0; j < nz && gdist(f[i + 1].la, f[i + 1].lo, z[j].la, z[j].lo) >= z[j].m; j++)
				;
			if (j < nz)
				continue;
			printf("%s\n{\"type\":\"Feature\",\"properties\":{\"kind\":\"track\"", first ? "" : ",");
			if (!nt)
				printf(",\"start\":%s", tfmt(a, f[i].t));
			printf("},\"geometry\":{\"type\":\"LineString\",\"coordinates\":[[%.*f,%.*f]", dec, f[i].lo, dec, f[i].la);
			first = 0;
			seg = 1;
		} else if (ok && seg)
			printf(",[%.*f,%.*f]", dec, f[i].lo, dec, f[i].la);
		else if (seg) {
			printf("]}}");
			seg = 0;
		}
	}
	if (seg)
		printf("]}}");
	printf("\n]}\n");
	if (out)
		warn("%lld cells left out by -x", (long long)out);
	return fin();
}

#define TRK 65536
#define CV 16384
struct mpt {
	int64_t t;
	double la, lo, v;
	short g;
};

struct mcell {
	int64_t row, col;
	double size, n, us, cpm, lo, hi, gp;
	int v, days, used;
};

struct mview {
	struct mpt *p;
	int np, hp;
	long drop, clost;
	struct mcell *c;
	int nc;
	double sens;
	char (*lab)[32];
	int nlab;
};

struct mstate {
	int init, proj, autop, fit, follow, grat, layer, track, names, cross, w, h;
	double la, lo, mpp, cla, clo;
	struct rmap m[4];
	int nm;
	char err[200];
	int nbg;
	double optsens;
};

static struct mstate ms;
enum { LVERD, LRATE, LGP, LTIME, LUNC, LDAYS, LDOSE, LNONE };
static const char *lnames[] = {"verdict", "rate", "gp", "time", "unc", "days", "dose", "none"};
static const char *lunit[] = {"", "CPM", "CPM, gamma-Poisson", "s observed", "relative width of interval", "days", "uSv/h, estimate", ""};

static struct mview *
mv(struct view *v)
{
	struct mview *m = v->priv;

	if (!m) {
		m = v->priv = xalloc(sizeof *m);
		m->p = xalloc(TRK * sizeof *m->p);
		m->c = xalloc(CV * sizeof *m->c);
		m->lab = xalloc(256 * sizeof *m->lab);
		m->sens = NAN;
	}
	return m;
}

static void
mreset(struct view *v)
{
	struct mview *m = v->priv;

	if (m) {
		free(m->p);
		free(m->c);
		free(m->lab);
	}
	free(m);
	v->priv = 0;
}

static struct mpt *
mat(struct mview *m, int i)
{
	return &m->p[(m->hp + i) % TRK];
}

static void
mfeed(struct view *v, const struct rec *r)
{
	struct mview *m = mv(v);
	struct mpt *p;
	double x[NV], la, lo, val = NAN;
	char s[NV][64], g[1][64];
	int gi = -1, i;

	if (v->vf) {
		for (i = 0; i < NV; i++)
			x[i] = NAN;
		vmexpr(v->vf, r, x, s, NV);
		la = x[0];
		lo = x[1];
		val = v->nf > 2 ? x[2] : NAN;
		if (isnan(la) && isnan(lo))
			return;
		if (v->vg && vmexpr(v->vg, r, x, g, 1) == 1 && g[0][0]) {
			for (gi = 0; gi < m->nlab && strncmp(m->lab[gi], g[0], 31); gi++)
				;
			if (gi == 256)
				gi = -1;
			else if (gi == m->nlab)
				scpy(m->lab[m->nlab++], g[0], 32);
		}
	} else if (riskey(r, "fix")) {
		la = rval(r, "lat");
		lo = rval(r, "lon");
		val = rval(r, "alt");
	} else if (riskey(r, "cell")) {
		int64_t row = rint64(r, "row"), col = rint64(r, "col");
		double size = rval(r, "size");
		uint32_t k = hcell(row, col) % CV;
		struct mcell *c;
		const char *vd = rget(r, "verdict");
		if (!(size >= 1) || !(rval(r, "us") > 0))
			return;
		while (m->c[k].used && (m->c[k].row != row || m->c[k].col != col || m->c[k].size != size))
			k = (k + 1) % CV;
		c = &m->c[k];
		if (!c->used) {
			if (m->nc >= CV - 1) {
				m->clost++;
				return;
			}
			m->nc++;
			c->used = 1;
			c->row = row;
			c->col = col;
			c->size = size;
		}
		c->n = rval(r, "n");
		c->us = rval(r, "us");
		c->cpm = rval(r, "cpm");
		c->lo = rval(r, "lo");
		c->hi = rval(r, "hi");
		c->gp = rval(r, "gp");
		c->days = (int)rint64(r, "days");
		for (c->v = VINS, i = 0; vd && i < 4; i++)
			if (!strcmp(verds[i], vd))
				c->v = i;
		return;
	} else {
		if (riskey(r, "cfg") && r->nf > 4 && !strcmp(r->f[3], "tubeSensitivity"))
			m->sens = rval(r, "value");
		return;
	}
	if (!(fabs(la) <= 90) || !(fabs(lo) <= 180))
		la = lo = NAN;
	if (m->np == TRK) {
		m->hp = (m->hp + 1) % TRK;
		m->np--;
		m->drop++;
		v->drop++;
	}
	p = mat(m, m->np++);
	p->t = r->t;
	p->la = la;
	p->lo = lo;
	p->v = val;
	p->g = gi;
}

static void
mload(const char *f)
{
	const char *e;

	if (ms.nm == LEN(ms.m))
		return;
	e = rmopen(&ms.m[ms.nm], f);
	if (e) {
		snprintf(ms.err, sizeof ms.err, "%.120s: %s", f, e);
		rmclose(&ms.m[ms.nm]);
	} else
		ms.nm++;
}

static void
minit(struct view *v)
{
	const char *o = vopt(v, "proj"), *d;
	char b[1024], *s;
	int i, given = 0, grid = v->vt->name[0] == 'g';
	ssize_t n;

	ms.init = 1;
	ms.fit = 1;
	ms.proj = grid ? PLOCAL : PEQUI;
	ms.autop = !grid && !o;
	for (i = 0; o && i < 3; i++)
		if (!strcmp(o, pnames[i]))
			ms.proj = i;
	ms.follow = vopt(v, "follow") != 0;
	ms.grat = vopt(v, "graticule") != 0;
	o = vopt(v, "layer");
	for (i = 0; o && i < LEN(lnames); i++)
		if (!strcmp(o, lnames[i]))
			ms.layer = i;
	o = vopt(v, "track");
	ms.track = !o ? 1 : !strcmp(o, "alt") ? 2 : atoi(o);
	o = vopt(v, "labels");
	ms.names = !o || atoi(o);
	o = vopt(v, "sens");
	ms.optsens = o ? fnum(o) : NAN;
	ms.cla = ms.clo = NAN;
	for (i = 0; i < v->nopt; i++)
		if (!strncmp(v->opt[i], "map=", 4)) {
			given = 1;
			if (strcmp(v->opt[i], "map=none"))
				mload(v->opt[i] + 4);
		}
	if (!given && !grid) {
		d = getenv("RADSCOPE_SHARE");
		if (d)
			snprintf(b, sizeof b, "%s/world.rmap", d);
		else {
			n = readlink("/proc/self/exe", b, sizeof b - 32);
			b[n > 0 ? n : 0] = 0;
			s = strrchr(b, '/');
			strcpy(s ? s : b, "/share/world.rmap");
			if (access(b, R_OK))
				strcpy(b, "/usr/share/radscope/world.rmap");
		}
		mload(b);
	}
	o = vopt(v, "span");
	ms.mpp = o ? -fnum(o) * 1000 : 0;
	o = vopt(v, "center");
	if (o && sscanf(o, "%lf,%lf", &ms.la, &ms.lo) == 2 && fabs(ms.la) <= 90 && fabs(ms.lo) <= 180)
		ms.fit = 0;
	else if (ms.mpp < 0)
		ms.fit = 2;
}

static double
pxh(struct fb *f)
{
	return f->sx * f->asp / f->sy;
}

static int
topx(struct view *v, double la, double lo, double *x, double *y)
{
	struct fb *f = &v->fb;
	double X, Y, X0, Y0;

	if (fwd(ms.proj, ms.la, ms.lo, la, lo, &X, &Y) || fwd(ms.proj, ms.la, ms.lo, ms.la, ms.lo, &X0, &Y0))
		return -1;
	*x = f->w / 2.0 + (X - X0) / ms.mpp;
	*y = (f->h + f->sy) / 2.0 - (Y - Y0) / (ms.mpp * pxh(f));
	return 0;
}

static int
togeo(struct view *v, double x, double y, double *la, double *lo)
{
	struct fb *f = &v->fb;
	double X0, Y0;

	if (fwd(ms.proj, ms.la, ms.lo, ms.la, ms.lo, &X0, &Y0))
		return -1;
	return inv(ms.proj, ms.la, ms.lo, X0 + (x - f->w / 2.0) * ms.mpp, Y0 + ((f->h + f->sy) / 2.0 - y) * ms.mpp * pxh(f), la, lo);
}

static double
ground(void)
{
	double c = cos(ms.la * RAD);

	return ms.proj == PLOCAL ? 1 : c < 0.01 ? 0.01 : c;
}

static double
wrap(double lo, double c)
{
	while (lo - c > 180)
		lo -= 360;
	while (lo - c < -180)
		lo += 360;
	return lo;
}

static void
dofit(struct view *v)
{
	struct mview *m = mv(v);
	struct fb *f = &v->fb;
	double s = 90, n = -90, w = 1e9, e = -1e9, la0, lo0, la1, lo1, ref = NAN, x, y, X, Y, a, b;
	int i, any = 0;

	for (i = 0; i < m->np; i++) {
		struct mpt *p = mat(m, i);
		if (isnan(p->la))
			continue;
		if (isnan(ref))
			ref = p->lo;
		x = wrap(p->lo, ref);
		s = p->la < s ? p->la : s;
		n = p->la > n ? p->la : n;
		w = x < w ? x : w;
		e = x > e ? x : e;
		any = 1;
	}
	for (i = 0; i < CV; i++) {
		struct mcell *c = &m->c[i];
		if (!c->used || cellbox(c->row, c->col, c->size, &la0, &lo0, &la1, &lo1))
			continue;
		if (isnan(ref))
			ref = lo0;
		x = wrap(lo0, ref);
		s = la0 < s ? la0 : s;
		n = la1 > n ? la1 : n;
		w = x < w ? x : w;
		e = x + lo1 - lo0 > e ? x + lo1 - lo0 : e;
		any = 1;
	}
	if (!any) {
		s = -90;
		n = 90;
		w = -180;
		e = 180;
		for (i = 0; i < ms.nm; i++) {
			s = ms.m[0].b[1] * E7;
			n = ms.m[0].b[3] * E7;
			w = ms.m[0].b[0] * E7;
			e = ms.m[0].b[2] * E7;
		}
		if (e - w > 350) {
			w = -180;
			e = 180;
			s = -90;
			n = 90;
		}
		if (ms.proj == PMERC) {
			s = s < -MLAT ? -MLAT : s;
			n = n > MLAT ? MLAT : n;
		}
	}
	ms.la = (s + n) / 2;
	ms.lo = wrap((w + e) / 2, 0) + 0.0;
	if (ms.proj == PLOCAL && e - w > 170) {
		ms.mpp = PI * ER / (f->w / 2.0);
		return;
	}
	if (ms.mpp < 0) {
		ms.mpp = -ms.mpp / f->w / ground();
		return;
	}
	if (ms.mpp > 0 && ms.fit == 2)
		return;
	if (ms.proj == PMERC) {
		double y0, y1;
		fwd(PMERC, 0, 0, s, 0, &x, &y0);
		fwd(PMERC, 0, 0, n, 0, &x, &y1);
		inv(PMERC, 0, 0, 0, (y0 + y1) / 2, &ms.la, &x);
	}
	fwd(ms.proj, ms.la, ms.lo, s, w, &x, &y);
	fwd(ms.proj, ms.la, ms.lo, n, e, &X, &Y);
	a = fabs(X - x) / (f->w * (any ? 0.9 : 1));
	b = fabs(Y - y) / ((f->h - 2.0 * f->sy) * (any ? 0.9 : 1) * pxh(f));
	if (f->h <= 2 * f->sy)
		b = a;
	ms.mpp = a > b ? a : b;
	if (any && ms.mpp < 100.0 / f->w)
		ms.mpp = 100.0 / f->w;
}

struct vbox {
	double s, n, w, e;
};

static void
viewbox(struct view *v, struct vbox *b)
{
	struct fb *f = &v->fb;
	double la, lo, x, y;
	int i, bad = 0;

	b->s = 90;
	b->n = -90;
	b->w = 1e9;
	b->e = -1e9;
	for (i = 0; i < 4 * 32; i++) {
		double t = (i % 32) / 31.0;
		x = i < 64 ? t * f->w : i < 96 ? 0 : f->w;
		y = i < 32 ? 0 : i < 64 ? f->h : t * f->h;
		if (togeo(v, x, y, &la, &lo)) {
			bad = 1;
			continue;
		}
		b->s = la < b->s ? la : b->s;
		b->n = la > b->n ? la : b->n;
		b->w = lo < b->w ? lo : b->w;
		b->e = lo > b->e ? lo : b->e;
	}
	if (ms.proj == PLOCAL) {
		if (bad) {
			b->s = -90;
			b->n = 90;
			b->w = ms.lo - 180;
			b->e = ms.lo + 180;
		} else
			for (i = -90; i <= 90; i += 180)
				if (!topx(v, i, ms.lo, &x, &y) && y >= 0 && y < f->h && x >= 0 && x < f->w) {
					b->s = i < 0 ? -90 : b->s;
					b->n = i > 0 ? 90 : b->n;
					b->w = ms.lo - 180;
					b->e = ms.lo + 180;
				}
	} else {
		double d;
		if (bad || b->s > b->n) {
			if (togeo(v, f->w / 2.0, 0, &la, &lo))
				b->n = 90;
			if (togeo(v, f->w / 2.0, f->h, &la, &lo))
				b->s = -90;
		}
		d = f->w / 2.0 * ms.mpp / ER / RAD;
		b->w = ms.lo - d;
		b->e = ms.lo + d;
	}
	b->s -= (b->n - b->s) * 0.05;
	b->n += (b->n - b->s) * 0.05;
	b->w -= (b->e - b->w) * 0.02;
	b->e += (b->e - b->w) * 0.02;
	la = ms.proj == PMERC ? MLAT : 90;
	b->s = b->s < -la ? -la : b->s;
	b->n = b->n > la ? la : b->n;
}

static void
shclip(const double *p, int n, struct geom *o, const struct vbox *b)
{
	static double *t[2];
	static int cap;
	int e, i, m, k = 0;
	double lim[4], x0, y0, x1, y1, a0, a1, u;

	if (2 * n + 16 > cap) {
		cap = 4 * n + 64;
		for (i = 0; i < 2; i++) {
			t[i] = realloc(t[i], 2 * cap * sizeof **t);
			if (!t[i])
				die(EFAIL, "out of memory");
		}
	}
	lim[0] = b->w;
	lim[1] = -b->e;
	lim[2] = b->s;
	lim[3] = -b->n;
	memcpy(t[0], p, 2 * n * sizeof *p);
	for (e = 0; e < 4; e++) {
		double *s = t[k], *d;
		int c = e / 2;
		double sg = e & 1 ? -1 : 1;
		if (2 * n + 2 > cap) {
			cap = 4 * n + 64;
			for (i = 0; i < 2; i++) {
				t[i] = realloc(t[i], 2 * cap * sizeof **t);
				if (!t[i])
					die(EFAIL, "out of memory");
			}
			s = t[k];
		}
		d = t[!k];
		for (i = m = 0; i < n; i++) {
			int j = (i + 1) % n;
			x0 = s[2 * i];
			y0 = s[2 * i + 1];
			x1 = s[2 * j];
			y1 = s[2 * j + 1];
			a0 = sg * (c ? y0 : x0) - lim[e];
			a1 = sg * (c ? y1 : x1) - lim[e];
			if (a0 >= 0) {
				d[2 * m] = x0;
				d[2 * m++ + 1] = y0;
			}
			if ((a0 >= 0) != (a1 >= 0)) {
				u = a0 / (a0 - a1);
				d[2 * m] = x0 + u * (x1 - x0);
				d[2 * m++ + 1] = y0 + u * (y1 - y0);
			}
		}
		n = m;
		k = !k;
		if (!n)
			return;
	}
	gring(o);
	for (i = 0; i < n; i++)
		gadd(o, t[k][2 * i], t[k][2 * i + 1]);
}

struct labl {
	double x, y;
	const char *s;
	int rank;
};

static int
lcmp(const void *a, const void *b)
{
	const struct labl *x = a, *y = b;

	return x->rank != y->rank ? x->rank - y->rank : strcmp(x->s, y->s);
}

static void
basemap(struct view *v, struct rmap *m, const struct vbox *b, struct labl *lb, int *nl, int maxl)
{
	static const uint32_t cc[] = {RGB(38, 46, 38), RGB(20, 40, 70), RGB(40, 80, 130), RGB(120, 130, 120), RGB(130, 110, 80), RGB(130, 125, 100), RGB(110, 90, 110), RGB(60, 55, 50), RGB(200, 200, 200), RGB(120, 120, 120)};
	static struct geom g, o;
	struct fb *f = &v->fb;
	struct lvl *l;
	int i, k, at, r, j, coast = 0, solid = v->depth != DMONO && f->mode != MASCII && f->mode != MBRAILLE, rmax;
	double deg = ms.mpp / ER / RAD, gw, gh, x, y, px, py, sh;
	uint32_t q, t;

	for (i = 0; i < m->nl - 1 && m->l[i + 1].tol * E7 <= deg; i++)
		;
	l = &m->l[i];
	for (t = 0; t < l->nf && !coast; t++)
		coast = m->p[l->fo + 32 * t] == CCOAST;
	rmax = ms.mpp > 2000 ? 1 : ms.mpp > 500 ? 2 : ms.mpp > 150 ? 4 : ms.mpp > 30 ? 6 : 255;
	gw = (m->b[2] - (double)m->b[0]) * E7 / l->nx;
	gh = (m->b[3] - (double)m->b[1]) * E7 / l->ny;
	for (k = -1; k <= 1; k++) {
		int x0, x1, y0, y1, X, Y;
		sh = 360.0 * k;
		if (k && ms.proj == PLOCAL && b->e - b->w >= 359)
			continue;
		if (b->e < m->b[0] * E7 + sh || b->w > m->b[2] * E7 + sh || b->n < m->b[1] * E7 || b->s > m->b[3] * E7)
			continue;
		x0 = gw > 0 ? (int)floor((b->w - sh - m->b[0] * E7) / gw) : 0;
		x1 = gw > 0 ? (int)floor((b->e - sh - m->b[0] * E7) / gw) : 0;
		y0 = gh > 0 ? (int)floor((b->s - m->b[1] * E7) / gh) : 0;
		y1 = gh > 0 ? (int)floor((b->n - m->b[1] * E7) / gh) : 0;
		x0 = x0 < 0 ? 0 : x0;
		y0 = y0 < 0 ? 0 : y0;
		x1 = x1 >= (int)l->nx ? (int)l->nx - 1 : x1;
		y1 = y1 >= (int)l->ny ? (int)l->ny - 1 : y1;
		memset(m->seen, 0, l->nf);
		for (Y = y0; Y <= y1; Y++)
			for (X = x0; X <= x1; X++) {
				const unsigned char *ip = m->p + l->io;
				uint32_t c = Y * l->nx + X;
				for (q = g32(ip + 4 * c); q < g32(ip + 4 * c + 4); q++)
					m->seen[g32(ip + 4 * ((uint32_t)l->nx * l->ny + 1 + q))] = 1;
			}
		for (t = 0; t < l->nf; t++) {
			const unsigned char *p = m->p + l->fo + 32 * t;
			uint32_t col;
			if (!m->seen[t])
				continue;
			if ((int32_t)g32(p + 8) * E7 + sh > b->e || (int32_t)g32(p + 16) * E7 + sh < b->w || (int32_t)g32(p + 12) * E7 > b->n || (int32_t)g32(p + 20) * E7 < b->s)
				continue;
			if ((p[0] == CROAD || p[0] == CRAIL || p[0] == CRIVER) && p[1] > rmax)
				continue;
			if (p[0] == CBUILD && ms.mpp > 10)
				continue;
			if (decode(m, l, t, &g))
				continue;
			col = cc[p[0]];
			if (p[2] == 0) {
				if (!topx(v, g.np ? g.xy[1] : 0, g.np ? g.xy[0] + sh : 0, &x, &y) && x >= 0 && x < f->w && y >= f->sy && y < f->h && g32(p + 4) != NONE && *nl < maxl) {
					lb[*nl].x = x;
					lb[*nl].y = y;
					lb[*nl].rank = p[1];
					lb[(*nl)++].s = m->str + g32(p + 4);
				}
				continue;
			}
			if (p[2] == 2) {
				o.nr = o.np = 0;
				for (i = at = 0; i < g.np; i++)
					g.xy[2 * i] += sh;
				for (r = 0; r < g.nr; at += g.ring[r++]) {
					int n = g.ring[r];
					if (n > 1 && g.xy[2 * at] == g.xy[2 * (at + n - 1)] && g.xy[2 * at + 1] == g.xy[2 * (at + n - 1) + 1])
						n--;
					if (n > 2)
						shclip(g.xy + 2 * at, n, &o, b);
				}
				for (i = 0; i < o.np; i++)
					if (!topx(v, o.xy[2 * i + 1], o.xy[2 * i], &x, &y)) {
						o.xy[2 * i] = x;
						o.xy[2 * i + 1] = y;
					}
				if (solid && o.np)
					fbpolys(f, o.xy, o.ring, o.nr, col);
				else if (p[0] == CLAKE || p[0] == CBUILD || (p[0] == CLAND && !coast))
					for (r = at = 0; r < o.nr; at += o.ring[r++])
						for (j = 0; j < o.ring[r]; j++) {
							const double *A = o.xy + 2 * (at + j), *B = o.xy + 2 * (at + (j + 1) % o.ring[r]);
							fbline(f, A[0], A[1], B[0], B[1], p[0] == CLAND ? cc[CCOAST] : cc[CRIVER]);
						}
				continue;
			}
			for (r = at = 0; r < g.nr; at += g.ring[r++]) {
				int pv = 0;
				px = py = 0;
				for (j = 0; j < g.ring[r]; j++) {
					int ok = !topx(v, g.xy[2 * (at + j) + 1], g.xy[2 * (at + j)] + sh, &x, &y);
					if (ok && ms.proj == PLOCAL && fabs(x - px) > f->w * 4.0 && pv)
						ok = 0;
					if (ok && pv)
						fbline(f, px, py, x, y, col);
					px = x;
					py = y;
					pv = ok;
				}
			}
		}
	}
}

static double
lval(struct mview *m, const struct mcell *c)
{
	double s = isnan(ms.optsens) ? m->sens : ms.optsens;

	switch (ms.layer) {
	case LRATE: return c->cpm;
	case LGP: return c->gp;
	case LTIME: return c->us / 1e6;
	case LUNC: return c->cpm > 0 ? (c->hi - c->lo) / c->cpm : NAN;
	case LDAYS: return c->days;
	case LDOSE: return s > 0 ? c->cpm / s : NAN;
	}
	return c->v;
}

static void
dmap(struct view *v)
{
	static const uint32_t vc[] = {RGB(120, 120, 120), RGB(0, 150, 100), RGB(240, 140, 40), RGB(230, 40, 120)};
	static const char vch[] = ".oEC";
	struct fb *f = &v->fb;
	struct mview *m = mv(v);
	struct vbox b;
	struct labl *lb;
	int i, j, k, nl = 0, mono = v->depth == DMONO || f->mode == MASCII, cnt[4] = {0}, row;
	double x, y, px = 0, py = 0, la, lo, lo_ = INFINITY, hi = -INFINITY, q;
	unsigned char *occ;
	int pv = 0;
	struct mpt *p, *last = 0, *atc = 0;

	if (!ms.init)
		minit(v);
	if (f->cols < 4 || f->rows < 3)
		return;
	for (i = m->np - 1; i >= 0 && !last; i--)
		if (!isnan(mat(m, i)->la))
			last = mat(m, i);
	if (ms.fit) {
		double keep = ms.mpp;
		if (ms.autop)
			ms.proj = PEQUI;
		dofit(v);
		if (ms.autop && ms.mpp * f->w * ground() < 2e6) {
			ms.proj = PLOCAL;
			ms.mpp = keep;
			dofit(v);
		}
	}
	if (ms.mpp < 0) {
		if (ms.autop)
			ms.proj = -ms.mpp < 2e6 ? PLOCAL : PEQUI;
		ms.mpp = -ms.mpp / f->w / ground();
	}
	if (!(ms.mpp > 0))
		ms.mpp = 2 * PI * ER / f->w;
	if (ms.w && ms.w != f->w && !ms.fit)
		ms.mpp *= (double)ms.w / f->w;
	ms.w = f->w;
	if (ms.follow && last) {
		ms.la = last->la;
		ms.lo = last->lo;
	}
	fbclip(f, 0, 1, f->cols, f->rows - 1);
	viewbox(v, &b);
	lb = xalloc(1024 * sizeof *lb);
	for (i = 0; i < ms.nm; i++)
		basemap(v, &ms.m[i], &b, lb, &nl, 1024);
	if (ms.grat) {
		static const double st[] = {30, 20, 10, 5, 2, 1, 0.5, 0.2, 0.1, 0.05, 0.02, 0.01, 0.005, 0.002, 0.001, 0.0005, 0.0002, 0.0001};
		double s = st[LEN(st) - 1], t;
		int lx = 0;
		for (i = 0; i < LEN(st); i++)
			if ((b.n - b.s) / st[i] >= 3) {
				s = st[i];
				break;
			}
		for (la = ceil(b.s / s) * s; la <= b.n; la += s)
			for (pv = j = 0, t = b.w; fabs(la) < 89.9999 && t <= b.e; t += (b.e - b.w) / 120) {
				k = !topx(v, la, t, &x, &y);
				if (pv && k)
					fbline(f, px, py, x, y, RGB(60, 60, 80));
				if (!j && k && x >= 0 && x < f->w && y >= 2 * f->sy && y < f->h - f->sy) {
					fbtext(f, (int)(x / f->sx), (int)(y / f->sy), RGB(90, 90, 120), 0, "%.6g", fabs(la) < 1e-9 ? 0 : la);
					j = 1;
				}
				px = x;
				py = y;
				pv = k;
			}
		for (lo = ceil(b.w / s) * s; lo <= b.e; lo += s)
			for (pv = j = 0, t = b.s; t <= b.n; t += (b.n - b.s) / 40) {
				k = !topx(v, t, lo, &x, &y);
				if (pv && k)
					fbline(f, px, py, x, y, RGB(60, 60, 80));
				if (!j && k && x >= 0 && x < f->w && y >= 2 * f->sy && y < f->h - f->sy) {
					if ((int)(x / f->sx) >= lx && (int)(x / f->sx) + 8 < f->cols)
						lx = (int)(x / f->sx) + 2 + fbtext(f, (int)(x / f->sx) + 1, f->rows - 2, RGB(90, 90, 120), 0, "%.6g", fabs(wrap(lo, 0)) < 1e-9 ? 0 : wrap(lo, 0));
					j = 1;
				}
				px = x;
				py = y;
				pv = k;
			}
	}
	if (ms.layer != LNONE && m->nc) {
		for (i = 0; i < CV; i++)
			if (m->c[i].used) {
				cnt[m->c[i].v]++;
				q = lval(m, &m->c[i]);
				if (isfinite(q)) {
					lo_ = q < lo_ ? q : lo_;
					hi = q > hi ? q : hi;
				}
			}
		for (k = 0; k < 4; k++)
			for (i = 0; i < CV; i++) {
				struct mcell *c = &m->c[i];
				double la0, lo0, la1, lo1, pg[8], r0, r1, c0, c1;
				uint32_t col;
				int bad = 0, ch;
				if (!c->used || c->v != k || cellbox(c->row, c->col, c->size, &la0, &lo0, &la1, &lo1))
					continue;
				q = lval(m, c);
				if (!isfinite(q))
					continue;
				lo = wrap((lo0 + lo1) / 2, ms.lo) - (lo0 + lo1) / 2;
				lo0 += lo;
				lo1 += lo;
				if (lo1 < b.w || lo0 > b.e || la1 < b.s || la0 > b.n)
					continue;
				bad |= topx(v, la0, lo0, pg, pg + 1);
				bad |= topx(v, la0, lo1, pg + 2, pg + 3);
				bad |= topx(v, la1, lo1, pg + 4, pg + 5);
				bad |= topx(v, la1, lo0, pg + 6, pg + 7);
				if (bad)
					continue;
				q = hi > lo_ ? (q - lo_) / (hi - lo_) : 0.5;
				col = ms.layer == LVERD ? vc[c->v] : cmap(v->cm, q);
				if (!mono) {
					fbpoly(f, pg, 4, col);
					fbset(f, (int)floor((pg[0] + pg[4]) / 2), (int)floor((pg[1] + pg[5]) / 2), col);
					continue;
				}
				ch = ms.layer == LVERD ? vch[c->v] : ".:-=+*#%@"[(int)(q * 8.999)];
				c0 = pg[6] / f->sx;
				c1 = pg[2] / f->sx;
				r0 = pg[7] / f->sy;
				r1 = pg[3] / f->sy;
				if (c1 - c0 > 2 * f->cols + 2 || r1 - r0 > 2 * f->rows + 2) {
					c0 = c0 < 0 ? 0 : c0;
					r0 = r0 < 0 ? 0 : r0;
					c1 = c1 > f->cols ? f->cols : c1;
					r1 = r1 > f->rows ? f->rows : r1;
				}
				for (y = ceil(r0 - 0.5); y < r1 - 0.5; y++)
					for (x = ceil(c0 - 0.5); x < c1 - 0.5; x++)
						fbputc(f, (int)x, (int)y, ch, col, 0);
				if (floor((c0 + c1) / 2) >= 0 && floor((r0 + r1) / 2) >= 0)
					fbputc(f, (int)floor((c0 + c1) / 2), (int)floor((r0 + r1) / 2), ch, col, 0);
			}
	}
	for (i = 0, lo_ = v->vf || ms.track == 2 ? INFINITY : 0, q = -INFINITY; i < m->np; i++) {
		p = mat(m, i);
		if (isfinite(p->v) && !isnan(p->la)) {
			lo_ = p->v < lo_ ? p->v : lo_;
			q = p->v > q ? p->v : q;
		}
	}
	for (i = pv = 0; i < m->np; i++) {
		uint32_t col = RGB(90, 150, 240);
		p = mat(m, i);
		if (v->cur != NOTIME && p->t <= v->cur && !isnan(p->la))
			atc = p;
		if (isnan(p->la) || topx(v, p->la, wrap(p->lo, ms.lo), &x, &y)) {
			pv = 0;
			continue;
		}
		if (v->vf || ms.track == 2)
			col = isfinite(p->v) ? cmap(v->cm, q > lo_ ? (p->v - lo_) / (q - lo_) : 0.5) : RGB(200, 200, 200);
		if (v->sel0 != NOTIME && p->t >= v->sel0 && p->t <= v->sel1)
			col = RGB(255, 255, 255);
		if (v->vf) {
			double r = isfinite(p->v) && q > lo_ && !vopt(v, "dots") ? (p->v - lo_) / (q - lo_) * 1.5 * f->sx : 0;
			fbcirc(f, x, y, r, col, 1);
			if (x >= 0 && y >= 0 && x < f->w && y < f->h)
				fbset(f, (int)x, (int)y, col);
			if (p->g >= 0 && nl < 1024) {
				lb[nl].x = x;
				lb[nl].y = y;
				lb[nl].rank = isfinite(p->v) && q > lo_ ? (int)(-1 - 100 * (p->v - lo_) / (q - lo_)) : -1;
				lb[nl++].s = m->lab[p->g];
			}
		} else if (ms.track) {
			if (pv && fabs(x - px) < f->w / 2.0)
				fbline(f, px, py, x, y, col);
			else if (x >= 0 && y >= 0 && x < f->w && y < f->h)
				fbset(f, (int)x, (int)y, col);
		}
		px = x;
		py = y;
		pv = 1;
	}
	occ = xalloc(f->cols * f->rows);
	for (i = 0; v->vf && i < m->np; i++)
		if (!isnan(mat(m, i)->la) && !topx(v, mat(m, i)->la, wrap(mat(m, i)->lo, ms.lo), &x, &y) && x >= 0 && y >= 0 && x < f->w && y < f->h)
			occ[(int)(y / f->sy) * f->cols + (int)(x / f->sx)] = 1;
	qsort(lb, nl, sizeof *lb, lcmp);
	for (i = 0; i < nl && ms.names; i++) {
		int w = 0, r = (int)(lb[i].y / f->sy), c = (int)(lb[i].x / f->sx), ok;
		const char *s = lb[i].s;
		while (*s) {
			u8get(&s);
			w++;
		}
		if (lb[i].x < 0 || lb[i].y < 0 || r < 1 || r >= f->rows - 1 || c < 0 || c >= f->cols || (lb[i].rank >= 0 && occ[r * f->cols + c]))
			continue;
		for (k = 0; k < 2; k++) {
			int a = k ? c - w : c + 1;
			if (a < 0 || a + w >= f->cols + k)
				continue;
			for (ok = 1, j = a; j < a + w; j++)
				ok &= !occ[r * f->cols + j];
			if (!ok)
				continue;
			for (j = a > 0 ? a - 1 : 0; j <= a + w && j < f->cols; j++)
				occ[r * f->cols + j] = 1;
			if (lb[i].rank >= 0)
				fbputc(f, c, r, f->mode == MASCII ? '*' : 0xb7, CTXT, 0);
			fbtext(f, a, r, lb[i].rank < 0 ? CTXT : RGB(170, 170, 160), 0, "%s", lb[i].s);
			break;
		}
	}
	free(occ);
	free(lb);
	if (last && !v->vf && !topx(v, last->la, wrap(last->lo, ms.lo), &x, &y) && x >= 0 && y >= 0)
		fbputc(f, (int)(x / f->sx), (int)(y / f->sy), f->mode == MASCII ? '@' : 0x25cf, CCUR, 0);
	if (atc && !topx(v, atc->la, wrap(atc->lo, ms.lo), &x, &y) && x >= 0 && y >= 0)
		fbputc(f, (int)(x / f->sx), (int)(y / f->sy), 'X', RGB(255, 255, 0), 0);
	if (ms.cross) {
		if (isnan(ms.cla)) {
			ms.cla = ms.la;
			ms.clo = ms.lo;
		}
		if (!topx(v, ms.cla, wrap(ms.clo, ms.lo), &x, &y) && x >= 0 && y >= 0)
			fbputc(f, (int)(x / f->sx), (int)(y / f->sy), '+', RGB(255, 255, 0), 0);
	}
	row = f->rows - 1;
	for (i = 0; i < f->cols; i++)
		fbputc(f, i, row, ' ', 0, 0);
	{
		double g = ms.mpp * f->sx * ground(), w = g * f->cols / 5, s = pow(10, floor(log10(w)));
		int n;
		s *= w / s >= 5 ? 5 : w / s >= 2 ? 2 : 1;
		n = (int)(s / g + 0.5);
		fbputc(f, 0, row, '|', CTXT, 0);
		for (i = 1; i < n; i++)
			fbputc(f, i, row, f->mode == MASCII ? '-' : 0x2500, CTXT, 0);
		fbputc(f, n < 1 ? 1 : n, row, '|', CTXT, 0);
		k = (n < 1 ? 1 : n) + 1;
		k += fbtext(f, k, row, CTXT, 0, s >= 1000 ? "%.0f km" : "%.0f m", s >= 1000 ? s / 1000 : s) + 1;
		k += fbtext(f, k, row, CTXT, 0, f->mode == MASCII ? "N^" : "N\342\206\221") + 1;
		if (ms.cross)
			k += fbtext(f, k, row, RGB(255, 255, 0), 0, "%.5f,%.5f", ms.cla, wrap(ms.clo, 0)) + 1;
		else
			k += fbtext(f, k, row, CDIM, 0, "%s %.4f,%.4f", pnames[ms.proj], fabs(ms.la) < 5e-5 ? 0 : ms.la, fabs(ms.lo) < 5e-5 ? 0 : ms.lo) + 1;
		for (i = 0; i < ms.nm; i++)
			if (*ms.m[i].meta[2])
				k += fbtext(f, k, row, CDIM, 0, "%s", ms.m[i].meta[2]) + 1;
	}
	for (i = 0; m->nc && ms.layer != LNONE && i < f->cols; i++)
		fbputc(f, i, 1, ' ', 0, 0);
	if (m->nc && ms.layer == LVERD) {
		k = 0;
		for (i = 0; i < 4; i++)
			k += fbtext(f, k, 1, vc[i], 0, "%c %s %d ", mono ? vch[i] : f->mode == MASCII ? '#' : ' ', verds[i], cnt[i]);
	} else if (m->nc && ms.layer != LNONE) {
		double a = INFINITY, z = -INFINITY;
		for (i = 0; i < CV; i++)
			if (m->c[i].used && isfinite(q = lval(m, &m->c[i]))) {
				a = q < a ? q : a;
				z = q > z ? q : z;
			}
		if (a > z)
			fbtext(f, 0, 1, CTXT, 0, "%s unavailable%s", lnames[ms.layer], ms.layer == LDOSE ? ": no sensitivity known" : ms.layer == LGP ? ": no background known" : "");
		else {
			k = fbtext(f, 0, 1, CTXT, 0, "%s %.4g ", lnames[ms.layer], a);
			for (i = 0; i < 12; i++)
				vheat(v, k++, 1, 1, 1, i / 11.0);
			fbtext(f, k, 1, CTXT, 0, " %.4g %s", z, lunit[ms.layer]);
		}
	}
	if (m->clost)
		fbtext(f, 0, 2, RGB(220, 110, 110), 0, "more than %d cells; %ld updates not shown", CV - 1, m->clost);
	if (ms.err[0])
		fbtext(f, 0, f->rows - 2, RGB(220, 110, 110), 0, "%s", ms.err);
	else if (!m->np && !m->nc && !ms.nm)
		vsay(v, "No positions and no cells. Use a stream with fix records, and radscope cells for the cells.");
}

static int
kmap(struct view *v, const char *k)
{
	struct fb *f = &v->fb;
	struct mview *m = mv(v);
	double x, y, la, lo, d, best = INFINITY;
	int i;

	if (!ms.init || f->cols < 4 || f->rows < 3)
		return 0;
	if (k[0] == '/' && sscanf(k + 1, "%lf,%lf", &la, &lo) == 2 && fabs(la) <= 90 && fabs(lo) <= 180) {
		ms.la = ms.cla = la;
		ms.lo = ms.clo = lo;
		ms.fit = ms.follow = 0;
		ms.cross = 1;
		return 1;
	}
	if (k[1])
		return 0;
	if (strchr("hjkl", k[0])) {
		double dx = k[0] == 'h' ? -1 : k[0] == 'l' ? 1 : 0, dy = k[0] == 'k' ? -1 : k[0] == 'j' ? 1 : 0;
		if (ms.cross) {
			if (!topx(v, ms.cla, wrap(ms.clo, ms.lo), &x, &y) && !togeo(v, x + dx * f->sx, y + dy * f->sy, &la, &lo)) {
				ms.cla = la;
				ms.clo = wrap(lo, 0);
			}
			return 1;
		}
		if (!togeo(v, f->w / 2.0 + dx * f->w / 8, (f->h + f->sy) / 2.0 + dy * f->h / 8, &la, &lo)) {
			ms.la = la;
			ms.lo = wrap(lo, 0);
			ms.fit = ms.follow = 0;
		}
		return 1;
	}
	switch (k[0]) {
	case '+': ms.mpp = ms.mpp / 1.5 < 0.01 ? 0.01 : ms.mpp / 1.5; ms.fit = 0; return 1;
	case '-': ms.mpp = ms.mpp * 1.5 * f->w > 2 * PI * ER ? 2 * PI * ER / f->w : ms.mpp * 1.5; ms.fit = 0; return 1;
	case '0': ms.fit = 1; ms.follow = 0; ms.mpp = 0; return 1;
	case 'f': ms.follow = !ms.follow; ms.fit = 0; return 1;
	case 'g': ms.grat = !ms.grat; return 1;
	case 'p':
		x = ms.mpp * ground();
		ms.autop = 0;
		ms.proj = (ms.proj + 1) % 3;
		ms.mpp = x / ground();
		return 1;
	case 'v': ms.layer = (ms.layer + 1) % LEN(lnames); return 1;
	case 'n': ms.names = !ms.names; return 1;
	case 'm':
		ms.cross = !ms.cross;
		ms.cla = ms.clo = NAN;
		return 1;
	case 't':
		la = ms.cross && !isnan(ms.cla) ? ms.cla : ms.la;
		lo = ms.cross && !isnan(ms.cla) ? ms.clo : ms.lo;
		for (i = 0; i < m->np; i++) {
			struct mpt *p = mat(m, i);
			if (!isnan(p->la) && (d = gdist(la, lo, p->la, p->lo)) < best) {
				best = d;
				v->cur = p->t;
			}
		}
		return 1;
	}
	return 0;
}

const struct vtype geotypes[] = {
	{"grid", "cells by verdict with the track, true to scale", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, dmap, mfeed, kmap, mreset},
	{"map", "the same on a basemap; any records with -f lat,lon[,value]", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, dmap, mfeed, kmap, mreset},
	{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}
};
