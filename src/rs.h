/*
 * Copyright (C) 2026 Ivan Gaydardzhiev
 * SPDX-License-Identifier: GPL-3.0-only
 */

#ifndef RS_H
#define RS_H

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define VERSION "1.0"
#define LMAX 4096
#define FMAX 64
#define LEN(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define NOTIME INT64_MIN

enum { EOK, EFAIL, EUSE, ETEST };

struct rec {
	int64_t t;
	int nf;
	char *f[FMAX];
	size_t len;
	char line[LMAX];
	char buf[LMAX];
};

struct lr {
	int fd;
	int eof;
	int skip;
	int nb;
	size_t a, b;
	long bad;
	char buf[LMAX * 4];
};

struct rng {
	uint64_t s[4];
};

struct key {
	const char *name;
	const char *vals;
};

struct fd {
	int fd;
	int wfd;
	pid_t pid;
	int reg;
	int sock;
};

extern const struct key schema[];
extern const char *argv0;
extern volatile sig_atomic_t quit;

void die(int code, const char *fmt, ...) __attribute__((noreturn, format(printf, 2, 3)));
void warn(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void usage(const char *help) __attribute__((noreturn));
double num(const char *s);
int64_t inum(const char *s);
int64_t tparse(const char *s);
int64_t now_ms(void);
int64_t mono_us(void);
void msleep(int ms);
char *tfmt(char *b, int64_t t);
int cmdhelp(int argc, char **argv, const char *help);
void sigs(void);
int fin(void);
void *xalloc(size_t n);
void scpy(char *d, const char *s, size_t n);

int rparse(struct rec *r, const char *l, size_t n);
const char *rget(const struct rec *r, const char *name);
int ridx(const char *key, const char *name);
double rnum(const struct rec *r, int i);
double fnum(const char *s);
double rval(const struct rec *r, const char *name);
int64_t rint64(const struct rec *r, const char *name);
int riskey(const struct rec *r, const char *key);
void rput(FILE *f, const struct rec *r);
void put(int64_t t, const char *src, const char *key, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
size_t esc(char *d, size_t n, const char *s, size_t l);
size_t unesc(char *d, size_t n, const char *s);
int okname(const char *s);

void lrinit(struct lr *l, int fd, int nb);
int lrget(struct lr *l, char **s, size_t *n);
int rnext(struct lr *l, struct rec *r);

void rseed(struct rng *r, uint64_t s);
uint64_t rnd(struct rng *r);
double runi(struct rng *r);
double rexp(struct rng *r);
double rnorm(struct rng *r);
int64_t rpois(struct rng *r, double mu);

int specopen(struct fd *f, const char *spec, int dup);
void specclose(struct fd *f);
int usock(const char *path, int srv);
int wrall(int fd, const void *b, size_t n);
int cloexec(int fd);
int nonblock(int fd);

enum { DOK, DWRAP, DRESET };
int dcalc(uint32_t a, uint32_t b, int64_t us, uint32_t *d);

double gamp(double a, double x);
double gamq(double a, double x);
double gaminv(double p, double a);
double chi2q(double p, double df);
double normq(double p);
double normsf(double z);
double betai(double a, double b, double x);
double ppmf(double k, double mu);
double pcdf(double k, double mu);
double pquant(double p, double mu);
double plo(double n, double c);
double phi(double n, double c);
double pratio(double n, double t, double n0, double t0);
double crit(double n0, double t0, double t, double a);
double dlim(double n0, double t0, double t, double a, double b);
double dtcorr(double r, double tau, int par);
double ksexp(const double *x, int n);

enum { VINS, VBG, VEL, VCONF };
extern const char *verds[];
int verdict(double n, double us, double n0, double us0, double alpha);

#define BBLK 1440
enum { BLEARN, BLOK, BHELD, BDRIFT };
extern const char *bstates[];
struct base {
	int64_t blkus, learnus;
	int nblk;
	double alpha;
	int64_t cn, cus;
	int64_t bn[BBLK];
	int64_t bus[BBLK];
	int head, cnt;
	int64_t wn, wus;
	int64_t an, aus;
	int64_t n, us;
	int64_t rejn, rejus;
	int run;
	int st;
	int64_t gn[10], gus[10];
	int gc, gk;
};
void baseinit(struct base *b, double blk, double learn, double win, double alpha);
void basefeed(struct base *b, int64_t n, int64_t us);
double baserate(const struct base *b);

struct seq {
	double r0, ratio, lo, h, s, last;
	double lr;
	int64_t n, us;
};
void seqinit(struct seq *q, double r0, double ratio, double lo, double h);
int seqfeed(struct seq *q, int64_t n, int64_t us);
double seqarl(double mu, double lr, double drift, double lo, double h);
double seqpdet(double mu, double lr, double drift, double lo, double h, int steps);
double seqh(double r0, double ratio, double dt, double lo, double farday);

struct vm;
struct vm *vmload(const char *src, size_t n, const char *name, int expr);
struct vm *vmfile(const char *path);
int vmexpr(struct vm *v, const struct rec *r, double *out, char (*s)[64], int max);
int vmbool(struct vm *v, const struct rec *r);
void vmlabel(struct vm *v, const struct rec *r);
void vmfree(struct vm *v);
int vmset(struct vm *v, const char *kv);
int vmcount(const struct vm *v);
const char *vmerror(void);
int open_tty(void);

void cellof(double lat, double lon, double size, int64_t *row, int64_t *col);
double celllat(int64_t row, double size);
double celllon(int64_t row, int64_t col, double size);
double gdist(double la1, double lo1, double la2, double lo2);
int cellbox(int64_t row, int64_t col, double size, double *la0, double *lo0, double *la1, double *lo1);

double acc(const char *id);

struct fb;
struct view;
struct vopt;

int csrc(int, char **);
int cemu(int, char **);
int carch(int, char **);
int cmerge(int, char **);
int creplay(int, char **);
int ctee(int, char **);
int cserve(int, char **);
int csub(int, char **);
int cderive(int, char **);
int cstat(int, char **);
int cdetect(int, char **);
int ccalc(int, char **);
int cchar(int, char **);
int cverify(int, char **);
int cc(int, char **);
int crun(int, char **);
int cview(int, char **);
int cui(int, char **);
int ccells(int, char **);
int cexport(int, char **);
int cgeo(int, char **);
int cstate(int, char **);
int calert(int, char **);
int cbench(int, char **);

#endif
