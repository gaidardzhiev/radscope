/*
 * Copyright (C) 2026 Ivan Gaydardzhiev
 * SPDX-License-Identifier: GPL-3.0-only
 */

#ifndef TERM_H
#define TERM_H
#include "rs.h"

#define RGB(r, g, b) (0x1000000u | (uint32_t)(r) << 16 | (uint32_t)(g) << 8 | (uint32_t)(b))
enum { MASCII, MHALF, MQUAD, MBRAILLE };
enum { DMONO, D16, D256, DTRUE };

struct cell {
	uint32_t cp, fg, bg;
};

struct fb {
	int cols, rows, mode, sx, sy, w, h;
	int cx0, cy0, cx1, cy1;
	double asp;
	uint32_t *px;
	struct cell *txt;
};

struct axis {
	double lo, hi;
	int log, time;
};

struct plot {
	struct fb *f;
	int x, y, w, h;
	struct axis ax, ay;
};

struct term {
	int fd, depth, uni, up;
	int cols, rows;
	struct cell *cur;
	int cc, cr;
	long bytes;
	char *ob;
	size_t on, ocap;
};

extern volatile sig_atomic_t winch;
extern const char *mnames[], *dnames[];

void fbinit(struct fb *f, int cols, int rows, int mode);
void fbfree(struct fb *f);
void fbclear(struct fb *f);
void fbclip(struct fb *f, int x, int y, int w, int h);
void fbset(struct fb *f, int x, int y, uint32_t c);
void fbline(struct fb *f, double x0, double y0, double x1, double y1, uint32_t c);
void fbrect(struct fb *f, double x0, double y0, double x1, double y1, uint32_t c);
void fbfill(struct fb *f, double x0, double y0, double x1, double y1, uint32_t c);
void fbcirc(struct fb *f, double x, double y, double r, uint32_t c, int fill);
void fbpoly(struct fb *f, const double *xy, int n, uint32_t c);
void fbpolys(struct fb *f, const double *xy, const int *ring, int nr, uint32_t c);
int fbtext(struct fb *f, int col, int row, uint32_t fg, uint32_t bg, const char *fmt, ...) __attribute__((format(printf, 6, 7)));
void fbputc(struct fb *f, int col, int row, uint32_t cp, uint32_t fg, uint32_t bg);
void fbcells(const struct fb *f, struct cell *out);
uint32_t cmap(int m, double x);
uint32_t chash(const char *s);
uint32_t cdim(uint32_t c, double k);
int u8put(char *b, uint32_t cp);
uint32_t u8get(const char **s);
uint32_t asciify(uint32_t cp);

double axpos(const struct axis *a, double v);
int axticks(const struct axis *a, double *v, int max);
void axlabel(const struct axis *a, double v, char *b, size_t n);
void axfit(struct axis *a, double lo, double hi);
double plx(const struct plot *p, double v);
double ply(const struct plot *p, double v);
void plaxes(struct plot *p, const char *xl, const char *yl, uint32_t c);

int tinit(struct term *t, int fd, int depth, int uni);
void tsize(struct term *t);
void tdraw(struct term *t, const struct cell *c, int cols, int rows);
void tfini(struct term *t);
void trestore(void);
int tdepth(void);
int tutf8(void);
int tmode(void);
void tdump(FILE *f, const struct cell *c, int cols, int rows);
void tframe(FILE *f, const struct cell *c, int cols, int rows, struct cell *prev, long seq, int64_t t);
#endif
