/*
 * Copyright (C) 2026 Ivan Gaydardzhiev
 * SPDX-License-Identifier: GPL-3.0-only
 */

#ifndef VIEWS_H
#define VIEWS_H
#include "term.h"

#define NV 8
enum { SDATA, SGAP, SBREAK };

struct samp {
	int64_t t, t0;
	double v[NV], c, b;
	short kind, g, s[NV];
};

struct vtype;

struct view {
	const struct vtype *vt;
	char **argv;
	struct vm *vf, *vflt, *vg, *vc, *ve;
	const char *key, *title, *lab[2], *f, *flt, *grp, *ev, *col;
	uint32_t cols[NV];
	int ncols, nf, cm, nb, dist, diff, hasg;
	double p, win, scale, conf, per, eps, learn;
	struct axis ax, ay;
	int fx, fy;
	int max;
	struct samp *s;
	int n, head, cap;
	long drop, seen, dpcs, noval;
	char (*cat)[64];
	int ncat;
	long catlost;
	struct base *base;
	int64_t last, now, clk, cur, sel0, sel1;
	double off, win0;
	int scroll, sim, live, ipc;
	int depth;
	struct fb fb;
	double prev;
	int hasprev;
	char **ln;
	int64_t *lt;
	int nl, lh;
	void *priv;
	const char *opt[16];
	int nopt;
};

struct vtype {
	const char *name, *desc, *key, *flt, *f, *grp, *ev;
	double p, win, scale;
	int log, dist;
	void (*draw)(struct view *);
	void (*feed)(struct view *, const struct rec *);
	int (*onkey)(struct view *, const char *);
	void (*reset)(struct view *);
};

#define CDIM RGB(130, 130, 130)
#define CTXT RGB(210, 210, 210)
#define CGAP RGB(90, 60, 60)
#define CCUR RGB(255, 255, 255)
#define CSEL RGB(70, 70, 110)

extern const struct vtype geotypes[];
struct samp *vat(struct view *v, int i);
void vsay(struct view *v, const char *s);
int vheat(struct view *v, int col, int row, int w, int h, double x);
const char *vopt(struct view *v, const char *name);
#endif
