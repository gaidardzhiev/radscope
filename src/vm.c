/*
 * Copyright (C) 2026 Ivan Gaydardzhiev
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "rs.h"
#include <ctype.h>
#include <setjmp.h>

#define SMAX 1024
#define CMAX 64
#define GMAX 256
#define LOCM 64
#define AMAX 64
#define AELM 1048576
#define IMAX 65536
#define KMAX 4096
#define FNM 128
#define RMAX 128
#define TMAX 65536
#define EMAX_ 10000
#define WMAX 65536
#define INST 16

enum {
	OHALT, ONUM, OSTR, OPOP, ODUP, OLDG, OSTG, OLDL, OSTL, OLDA, OSTA, OFLD, OSFLD, OFLDN, OSFLDN,
	OTIM, ONF, OADD, OSUB, OMUL, ODIV, OMOD, OPOW, ONEG, ONOT, OEQ, ONE, OLT, OLE, OGT, OGE, OHAS,
	OJMP, OJZ, OANDJ, OORJ, OCALL, ORET, OBI, ONEXT, OBOOL, ONOPS
};
static const char *ops[] = {
	"halt", "num", "str", "pop", "dup", "ldg", "stg", "ldl", "stl", "lda", "sta", "fld", "sfld", "fldn", "sfldn",
	"tim", "nf", "add", "sub", "mul", "div", "mod", "pow", "neg", "not", "eq", "ne", "lt", "le", "gt", "ge", "has",
	"jmp", "jz", "andj", "orj", "call", "ret", "bi", "next", "bool"
};

enum {
	BABS, BCEIL, BFLOOR, BROUND, BINT, BSQRT, BEXP, BLN, BLOG10, BSIN, BCOS, BTAN, BATAN2, BPOW, BMIN, BMAX, BISNAN, BNAN,
	BPPMF, BPCDF, BPQUANT, BPLO, BPHI, BGAMP, BGAMQ, BGAMINV, BCHI2Q, BNORMQ, BBETAI, BPRATIO, BCRIT, BDLIM, BDTCORR, BVERDICT, BCUSUMH, BSPRTH,
	BSSUM, BSCNT, BTSUM, BTCNT, BTPREV, BBASE, BBASEN, BBASEUS, BBASEST, BBASECFG, BCUSUM, BSPRT, BSTATS, BSTATP,
	BCROW, BCCOL, BCLAT, BCLON, BGDIST, BFMT, BEMIT, BALERT, BDRAW, BPRINT, BPASS, BNUMF
};

static const struct {
	const char *n;
	int lo, hi;
} bis[] = {
	{"abs", 1, 1}, {"ceil", 1, 1}, {"floor", 1, 1}, {"round", 1, 1}, {"int", 1, 1}, {"sqrt", 1, 1}, {"exp", 1, 1}, {"ln", 1, 1}, {"log10", 1, 1},
	{"sin", 1, 1}, {"cos", 1, 1}, {"tan", 1, 1}, {"atan2", 2, 2}, {"pow", 2, 2}, {"min", 2, 2}, {"max", 2, 2}, {"isnan", 1, 1}, {"nan", 0, 0},
	{"ppmf", 2, 2}, {"pcdf", 2, 2}, {"pquant", 2, 2}, {"plo", 2, 2}, {"phi", 2, 2}, {"gamp", 2, 2}, {"gamq", 2, 2}, {"gaminv", 2, 2}, {"chi2q", 2, 2},
	{"normq", 1, 1}, {"betai", 3, 3}, {"pratio", 4, 4}, {"crit", 4, 4}, {"dlim", 5, 5}, {"dtcorr", 3, 3}, {"verdict", 5, 5}, {"cusumh", 4, 4}, {"sprth", 5, 5},
	{"ssum", 3, 3}, {"scnt", 1, 1}, {"tsum", 3, 3}, {"tcnt", 1, 1}, {"tprev", 1, 1}, {"base", 3, 3}, {"basen", 1, 1}, {"baseus", 1, 1}, {"basest", 1, 1}, {"basecfg", 3, 3},
	{"cusum", 6, 6}, {"sprt", 7, 7}, {"stats", 1, 1}, {"statp", 1, 1},
	{"cellrow", 2, 2}, {"cellcol", 3, 3}, {"celllat", 2, 2}, {"celllon", 3, 3}, {"gdist", 4, 4},
	{"fmt", 1, 32}, {"emit", 1, 60}, {"alert", 3, 3}, {"draw", 1, 8}, {"print", 0, 60}, {"pass", 0, 0}
};

struct val {
	const char *s;
	double d;
};

struct fn {
	char name[32];
	int entry, np, nl;
};

enum { RBEGIN, REND, RTIMER, RRULE, REXPR };
struct rule {
	int kind, entry, nl;
	double per;
	int64_t next;
};

struct win {
	int64_t *t;
	double *x;
	int n, head, cap;
	double sum;
	int64_t tk;
	double tsum, tprev;
	int tn, tv;
};

struct lab {
	char key[64];
	char names[1024];
};

struct vm {
	double *k;
	int nk;
	char **sk;
	int nsk;
	double g[GMAX], gi[GMAX];
	char gn[GMAX][32];
	int ng;
	int as[AMAX], ao[AMAX];
	char an[AMAX][32];
	int na, atot;
	double *am;
	struct fn f[FNM];
	int nf;
	struct rule r[RMAX];
	int nr;
	uint32_t *c;
	int nc;
	long budget;
	char src[64];
	struct val st[SMAX];
	int sp;
	char tmp[TMAX];
	int tn;
	const struct rec *rec;
	int64_t t;
	int hast;
	long emits;
	char err[160];
	struct win w[INST];
	struct base *b[INST];
	double bl[INST], bw[INST];
	struct seq q[2][INST];
	int qi[2][INST];
	struct lab l[32];
	int nl;
	double ca[8][6], cv[8];
	int cn;
};

enum { TEOF, TNUM_, TSTR_, TNAME, TOP };
struct tok {
	int k;
	double d;
	char s[512];
};

struct comp {
	struct vm *v;
	const char *p, *e, *name;
	int line;
	struct tok t;
	struct { char n[32]; int slot; } loc[LOCM];
	int nloc, maxl;
	int infn, expr;
	int brk[64], nbrk, cont[64], ncont, loop;
	int depth;
	jmp_buf j;
	char err[256];
};

static void
cerr(struct comp *c, const char *fmt, ...)
{
	va_list ap;
	int n = snprintf(c->err, sizeof c->err, "%s:%d: ", c->name, c->line);

	if (n < 0 || n >= (int)sizeof c->err)
		n = 0;
	va_start(ap, fmt);
	vsnprintf(c->err + n, sizeof c->err - n, fmt, ap);
	va_end(ap);
	longjmp(c->j, 1);
}

static void
lex(struct comp *c)
{
	struct tok *t = &c->t;
	int n = 0;
	char *e, b[64];
	static const char *two[] = {"==", "!=", "<=", ">=", "&&", "||", "+=", "-=", "*=", "/=", 0};

	while (c->p < c->e && (isspace((unsigned char)*c->p) || *c->p == '#')) {
		if (*c->p == '#') {
			while (c->p < c->e && *c->p != '\n')
				c->p++;
			continue;
		}
		c->line += *c->p == '\n';
		c->p++;
	}
	t->s[0] = 0;
	if (c->p >= c->e) {
		t->k = TEOF;
		strcpy(t->s, "end of program");
		return;
	}
	if (isdigit((unsigned char)*c->p) || (*c->p == '.' && c->p + 1 < c->e && isdigit((unsigned char)c->p[1]))) {
		while (c->p < c->e && n < 60 && (isdigit((unsigned char)*c->p) || *c->p == '.' || *c->p == 'e' || *c->p == 'E' || ((*c->p == '-' || *c->p == '+') && n && (b[n - 1] == 'e' || b[n - 1] == 'E'))))
			b[n++] = *c->p++;
		b[n] = 0;
		t->k = TNUM_;
		t->d = strtod(b, &e);
		strcpy(t->s, b);
		if (*e || !isfinite(t->d))
			cerr(c, "bad number %s", b);
		return;
	}
	if (isalpha((unsigned char)*c->p) || *c->p == '_') {
		while (c->p < c->e && (isalnum((unsigned char)*c->p) || *c->p == '_')) {
			if (n >= 31)
				cerr(c, "name too long");
			t->s[n++] = *c->p++;
		}
		t->s[n] = 0;
		t->k = TNAME;
		return;
	}
	if (*c->p == '"') {
		for (c->p++; c->p < c->e && *c->p != '"'; c->p++) {
			char x = *c->p;
			if (n >= 500 || x == '\n' || !x)
				cerr(c, "unterminated or overlong string");
			if (x == '\\' && c->p + 1 < c->e) {
				x = *++c->p;
				x = x == 'n' ? '\n' : x == 't' ? '\t' : x;
			}
			t->s[n++] = x;
		}
		if (c->p >= c->e)
			cerr(c, "unterminated string");
		c->p++;
		t->s[n] = 0;
		t->k = TSTR_;
		return;
	}
	t->k = TOP;
	for (n = 0; two[n]; n++)
		if (c->p + 1 < c->e && c->p[0] == two[n][0] && c->p[1] == two[n][1]) {
			strcpy(t->s, two[n]);
			c->p += 2;
			return;
		}
	if (!strchr("+-*/%^()[]{},;<>=!?:$@~", *c->p) || !*c->p)
		cerr(c, "unexpected character 0x%02x", (unsigned char)*c->p);
	t->s[0] = *c->p++;
	t->s[1] = 0;
}

static int
is(struct comp *c, const char *s)
{
	return (c->t.k == TOP || c->t.k == TNAME) && !strcmp(c->t.s, s);
}

static int
acc_(struct comp *c, const char *s)
{
	if (!is(c, s))
		return 0;
	lex(c);
	return 1;
}

static void
want(struct comp *c, const char *s)
{
	if (!acc_(c, s))
		cerr(c, "expected %s before %s", s, c->t.s);
}

static int
emit(struct comp *c, int op, int a)
{
	struct vm *v = c->v;

	if (v->nc == IMAX)
		cerr(c, "program too long");
	v->c[v->nc] = (uint32_t)op | ((uint32_t)a << 8);
	return v->nc++;
}

static void
patch(struct comp *c, int at)
{
	c->v->c[at] = (c->v->c[at] & 255) | ((uint32_t)c->v->nc << 8);
}

static int
knum(struct comp *c, double d)
{
	struct vm *v = c->v;
	int i;

	for (i = 0; i < v->nk; i++)
		if (!memcmp(&v->k[i], &d, sizeof d))
			return i;
	if (v->nk == KMAX)
		cerr(c, "too many constants");
	v->k[v->nk] = d;
	return v->nk++;
}

static int
kstr(struct comp *c, const char *s)
{
	struct vm *v = c->v;
	int i;

	for (i = 0; i < v->nsk; i++)
		if (!strcmp(v->sk[i], s))
			return i;
	if (v->nsk == KMAX)
		cerr(c, "too many strings");
	v->sk[v->nsk] = strdup(s);
	return v->nsk++;
}

static int
fglob(struct vm *v, const char *s)
{
	int i;

	for (i = 0; i < v->ng; i++)
		if (!strcmp(v->gn[i], s))
			return i;
	return -1;
}

static int
farr(struct vm *v, const char *s)
{
	int i;

	for (i = 0; i < v->na; i++)
		if (!strcmp(v->an[i], s))
			return i;
	return -1;
}

static int
ffn(struct comp *c, const char *s)
{
	struct vm *v = c->v;
	int i;

	for (i = 0; i < v->nf; i++)
		if (!strcmp(v->f[i].name, s))
			return i;
	if (v->nf == FNM)
		cerr(c, "too many functions");
	scpy(v->f[v->nf].name, s, sizeof v->f[0].name);
	v->f[v->nf].entry = -1;
	v->f[v->nf].np = -1;
	return v->nf++;
}

static int
fbi(const char *s)
{
	int i;

	for (i = 0; i < BNUMF; i++)
		if (!strcmp(bis[i].n, s))
			return i;
	return -1;
}

static int
floc(struct comp *c, const char *s)
{
	int i;

	for (i = c->nloc - 1; i >= 0; i--)
		if (!strcmp(c->loc[i].n, s))
			return c->loc[i].slot;
	return -1;
}

static const char *kw[] = {"begin", "end", "every", "fn", "var", "arr", "budget", "if", "else", "while", "for", "break", "continue", "next", "return", "time", "key", "src", "nf", 0};

static void
newname(struct comp *c, const char *s)
{
	int i;

	for (i = 0; kw[i]; i++)
		if (!strcmp(kw[i], s))
			cerr(c, "%s is a reserved word", s);
	if (fbi(s) >= 0)
		cerr(c, "%s is a built-in function", s);
}

static void expr(struct comp *c);

static void
deep(struct comp *c)
{
	if (++c->depth > 200)
		cerr(c, "nested too deeply");
}

static void
primary(struct comp *c)
{
	char n[32];
	int i, a, s;

	deep(c);
	if (c->t.k == TNUM_) {
		emit(c, ONUM, knum(c, c->t.d));
		lex(c);
	} else if (c->t.k == TSTR_) {
		emit(c, OSTR, kstr(c, c->t.s));
		lex(c);
	} else if (acc_(c, "(")) {
		expr(c);
		want(c, ")");
	} else if (is(c, "$") || is(c, "@")) {
		s = c->t.s[0] == '@';
		lex(c);
		if (c->t.k == TNUM_) {
			emit(c, ONUM, knum(c, c->t.d));
			emit(c, s ? OSFLD : OFLD, 0);
			lex(c);
		} else if (c->t.k == TNAME) {
			emit(c, s ? OSFLDN : OFLDN, kstr(c, c->t.s));
			lex(c);
		} else {
			want(c, "(");
			expr(c);
			want(c, ")");
			emit(c, s ? OSFLD : OFLD, 0);
		}
	} else if (c->t.k == TNAME) {
		scpy(n, c->t.s, sizeof n);
		lex(c);
		if (acc_(c, "(")) {
			for (a = 0; !is(c, ")"); a++) {
				if (a)
					want(c, ",");
				expr(c);
			}
			lex(c);
			i = fbi(n);
			if (i >= 0) {
				if (a < bis[i].lo || a > bis[i].hi)
					cerr(c, "%s does not take %d arguments", n, a);
				if (c->expr && i >= BSSUM && i <= BSTATP)
					cerr(c, "%s needs a program", n);
				if (c->expr && i >= BEMIT)
					cerr(c, "%s needs a program", n);
				emit(c, OBI, i | a << 8);
			} else {
				if (c->expr)
					cerr(c, "unknown function %s", n);
				i = ffn(c, n);
				if (c->v->f[i].np < 0)
					c->v->f[i].np = a;
				if (c->v->f[i].np != a)
					cerr(c, "%s called with %d arguments", n, a);
				emit(c, OCALL, i);
			}
		} else if (acc_(c, "[")) {
			i = farr(c->v, n);
			if (i < 0)
				cerr(c, "%s is not an array", n);
			expr(c);
			want(c, "]");
			emit(c, OLDA, i);
		} else if (!strcmp(n, "time"))
			emit(c, OTIM, 0);
		else if (!strcmp(n, "nf"))
			emit(c, ONF, 0);
		else if (!strcmp(n, "key") || !strcmp(n, "src")) {
			emit(c, ONUM, knum(c, n[0] == 'k' ? 3 : 2));
			emit(c, OSFLD, 0);
		} else if ((i = floc(c, n)) >= 0)
			emit(c, OLDL, i);
		else if ((i = fglob(c->v, n)) >= 0)
			emit(c, OLDG, i);
		else if (c->expr) {
			for (i = 1; n[0] == 'f' && isdigit((unsigned char)n[i]); i++)
				;
			if (i > 1 && !n[i]) {
				emit(c, ONUM, knum(c, atoi(n + 1)));
				emit(c, OFLD, 0);
			} else
				emit(c, OFLDN, kstr(c, n));
		} else
			cerr(c, "undeclared name %s", n);
	} else
		cerr(c, "unexpected %s", c->t.s);
	c->depth--;
}

static void
unary(struct comp *c)
{
	deep(c);
	if (acc_(c, "-")) {
		unary(c);
		emit(c, ONEG, 0);
	} else if (acc_(c, "!")) {
		unary(c);
		emit(c, ONOT, 0);
	} else {
		primary(c);
		if (acc_(c, "^")) {
			unary(c);
			emit(c, OPOW, 0);
		}
	}
	c->depth--;
}

static void
term(struct comp *c)
{
	int o;

	unary(c);
	while (is(c, "*") || is(c, "/") || is(c, "%")) {
		o = c->t.s[0] == '*' ? OMUL : c->t.s[0] == '/' ? ODIV : OMOD;
		lex(c);
		unary(c);
		emit(c, o, 0);
	}
}

static void
sum(struct comp *c)
{
	int o;

	term(c);
	while (is(c, "+") || is(c, "-")) {
		o = c->t.s[0] == '+' ? OADD : OSUB;
		lex(c);
		term(c);
		emit(c, o, 0);
	}
}

static void
cmp(struct comp *c)
{
	static const char *s[] = {"==", "!=", "<", "<=", ">", ">=", "~", 0};
	int i;

	sum(c);
	for (i = 0; s[i]; i++)
		if (is(c, s[i])) {
			lex(c);
			sum(c);
			emit(c, i == 6 ? OHAS : OEQ + i, 0);
			return;
		}
}

static void
and(struct comp *c)
{
	int at[64], n = 0;

	cmp(c);
	while (acc_(c, "&&")) {
		if (n == 64)
			cerr(c, "too many operands");
		at[n++] = emit(c, OANDJ, 0);
		cmp(c);
	}
	if (n)
		emit(c, OBOOL, 0);
	while (n)
		patch(c, at[--n]);
}

static void
or(struct comp *c)
{
	int at[64], n = 0;

	and(c);
	while (acc_(c, "||")) {
		if (n == 64)
			cerr(c, "too many operands");
		at[n++] = emit(c, OORJ, 0);
		and(c);
	}
	if (n)
		emit(c, OBOOL, 0);
	while (n)
		patch(c, at[--n]);
}

static void
expr(struct comp *c)
{
	int a, b;

	deep(c);
	or(c);
	if (acc_(c, "?")) {
		a = emit(c, OJZ, 0);
		expr(c);
		b = emit(c, OJMP, 0);
		patch(c, a);
		want(c, ":");
		expr(c);
		patch(c, b);
	}
	c->depth--;
}

static void
simple(struct comp *c)
{
	char n[32];
	const char *p = c->p;
	int line = c->line, i, g, op;
	struct tok t = c->t;
	static const char *as[] = {"=", "+=", "-=", "*=", "/=", 0};

	if (c->t.k == TNAME) {
		scpy(n, c->t.s, sizeof n);
		lex(c);
		for (op = 0; as[op] && !is(c, as[op]); op++)
			;
		if (as[op]) {
			i = floc(c, n);
			g = i < 0 ? fglob(c->v, n) : -1;
			if (i < 0 && g < 0)
				cerr(c, "cannot assign to %s", n);
			lex(c);
			if (op)
				emit(c, i < 0 ? OLDG : OLDL, i < 0 ? g : i);
			expr(c);
			if (op)
				emit(c, OADD + op - 1, 0);
			emit(c, i < 0 ? OSTG : OSTL, i < 0 ? g : i);
			return;
		}
		if (is(c, "[") && (i = farr(c->v, n)) >= 0) {
			int at = c->v->nc;
			lex(c);
			expr(c);
			want(c, "]");
			for (op = 0; as[op] && !is(c, as[op]); op++)
				;
			if (as[op]) {
				lex(c);
				if (op) {
					emit(c, ODUP, 0);
					emit(c, OLDA, i);
				}
				expr(c);
				if (op)
					emit(c, OADD + op - 1, 0);
				emit(c, OSTA, i);
				return;
			}
			c->v->nc = at;
		}
		c->p = p;
		c->line = line;
		c->t = t;
	}
	expr(c);
	emit(c, OPOP, 0);
}

static void
setloc(struct comp *c, const char *n)
{
	if (c->nloc == LOCM)
		cerr(c, "too many locals");
	scpy(c->loc[c->nloc].n, n, sizeof c->loc[0].n);
	c->loc[c->nloc].slot = c->nloc;
	c->nloc++;
	if (c->nloc > c->maxl)
		c->maxl = c->nloc;
}

static void stmt(struct comp *c);

static void
block(struct comp *c)
{
	int n = c->nloc;

	want(c, "{");
	while (!is(c, "}")) {
		if (c->t.k == TEOF)
			cerr(c, "missing }");
		stmt(c);
	}
	lex(c);
	c->nloc = n;
}

static void
loopbody(struct comp *c, int top, int out, const char *sp, int sl, struct tok *st)
{
	int b = c->nbrk, k = c->ncont, i;

	c->loop++;
	stmt(c);
	c->loop--;
	for (i = k; i < c->ncont; i++)
		patch(c, c->cont[i]);
	c->ncont = k;
	if (sp) {
		const char *p = c->p;
		int l = c->line;
		struct tok t = c->t;
		c->p = sp;
		c->line = sl;
		c->t = *st;
		simple(c);
		c->p = p;
		c->line = l;
		c->t = t;
	}
	emit(c, OJMP, top);
	if (out >= 0)
		patch(c, out);
	for (i = b; i < c->nbrk; i++)
		patch(c, c->brk[i]);
	c->nbrk = b;
}

static void
stmt(struct comp *c)
{
	char n[32];
	int a, b, top;

	deep(c);
	if (is(c, "{"))
		block(c);
	else if (acc_(c, ";"))
		;
	else if (acc_(c, "var")) {
		if (c->t.k != TNAME)
			cerr(c, "expected a name");
		scpy(n, c->t.s, sizeof n);
		newname(c, n);
		lex(c);
		if (acc_(c, "="))
			expr(c);
		else
			emit(c, ONUM, knum(c, 0));
		setloc(c, n);
		emit(c, OSTL, c->nloc - 1);
		want(c, ";");
	} else if (acc_(c, "if")) {
		want(c, "(");
		expr(c);
		want(c, ")");
		a = emit(c, OJZ, 0);
		stmt(c);
		if (acc_(c, "else")) {
			b = emit(c, OJMP, 0);
			patch(c, a);
			stmt(c);
			patch(c, b);
		} else
			patch(c, a);
	} else if (acc_(c, "while")) {
		top = c->v->nc;
		want(c, "(");
		expr(c);
		want(c, ")");
		a = emit(c, OJZ, 0);
		loopbody(c, top, a, 0, 0, 0);
	} else if (acc_(c, "for")) {
		const char *sp = 0;
		int sl = 0, d = 0;
		struct tok st;
		memset(&st, 0, sizeof st);
		want(c, "(");
		if (!is(c, ";"))
			simple(c);
		want(c, ";");
		top = c->v->nc;
		a = -1;
		if (!is(c, ";")) {
			expr(c);
			a = emit(c, OJZ, 0);
		}
		want(c, ";");
		if (!is(c, ")")) {
			sp = c->p;
			sl = c->line;
			st = c->t;
			while (!(d == 0 && is(c, ")"))) {
				if (c->t.k == TEOF)
					cerr(c, "missing )");
				d += is(c, "(") - is(c, ")");
				lex(c);
			}
		}
		want(c, ")");
		loopbody(c, top, a, sp, sl, &st);
	} else if (is(c, "break") || is(c, "continue")) {
		b = c->t.s[0] == 'b';
		if (!c->loop)
			cerr(c, "%s outside a loop", c->t.s);
		if ((b ? c->nbrk : c->ncont) == 64)
			cerr(c, "too many jumps");
		lex(c);
		a = emit(c, OJMP, 0);
		if (b)
			c->brk[c->nbrk++] = a;
		else
			c->cont[c->ncont++] = a;
		want(c, ";");
	} else if (acc_(c, "next")) {
		emit(c, ONEXT, 0);
		want(c, ";");
	} else if (acc_(c, "return")) {
		if (!is(c, ";"))
			expr(c);
		else
			emit(c, ONUM, knum(c, 0));
		emit(c, c->infn ? ORET : OHALT, 0);
		want(c, ";");
	} else {
		simple(c);
		want(c, ";");
	}
	c->depth--;
}

static void
rule(struct comp *c, int kind, double per)
{
	struct vm *v = c->v;
	struct rule *r;
	int a = -1;

	if (v->nr == RMAX)
		cerr(c, "too many rules");
	r = &v->r[v->nr++];
	memset(r, 0, sizeof *r);
	r->kind = kind;
	r->per = per;
	r->entry = v->nc;
	c->nloc = c->maxl = 0;
	c->infn = 0;
	if (kind == RRULE && !is(c, "{")) {
		expr(c);
		a = emit(c, OJZ, 0);
	}
	block(c);
	if (a >= 0)
		patch(c, a);
	emit(c, OHALT, 0);
	r->nl = c->maxl;
}

static double
cnum(struct comp *c)
{
	double d, s = acc_(c, "-") ? -1 : 1;

	if (c->t.k != TNUM_)
		cerr(c, "expected a number before %s", c->t.s);
	d = c->t.d;
	lex(c);
	return s * d;
}

static void
item(struct comp *c)
{
	struct vm *v = c->v;
	double d;
	int i;

	if (acc_(c, "var")) {
		if (c->t.k != TNAME)
			cerr(c, "expected a name");
		newname(c, c->t.s);
		if (fglob(v, c->t.s) >= 0 || farr(v, c->t.s) >= 0)
			cerr(c, "%s declared twice", c->t.s);
		if (v->ng == GMAX)
			cerr(c, "too many globals");
		scpy(v->gn[v->ng], c->t.s, 32);
		lex(c);
		v->gi[v->ng] = acc_(c, "=") ? cnum(c) : 0;
		v->ng++;
		want(c, ";");
	} else if (acc_(c, "arr")) {
		if (c->t.k != TNAME)
			cerr(c, "expected a name");
		newname(c, c->t.s);
		if (fglob(v, c->t.s) >= 0 || farr(v, c->t.s) >= 0)
			cerr(c, "%s declared twice", c->t.s);
		if (v->na == AMAX)
			cerr(c, "too many arrays");
		scpy(v->an[v->na], c->t.s, 32);
		lex(c);
		want(c, "[");
		d = cnum(c);
		if (d < 1 || d != floor(d) || d + v->atot > AELM)
			cerr(c, "bad array size");
		v->as[v->na] = (int)d;
		v->ao[v->na++] = v->atot;
		v->atot += (int)d;
		want(c, "]");
		want(c, ";");
	} else if (acc_(c, "budget")) {
		d = cnum(c);
		if (d < 1 || d > 1e9)
			cerr(c, "bad budget");
		v->budget = (long)d;
		want(c, ";");
	} else if (acc_(c, "fn")) {
		if (c->t.k != TNAME)
			cerr(c, "expected a name");
		newname(c, c->t.s);
		i = ffn(c, c->t.s);
		if (v->f[i].entry >= 0)
			cerr(c, "%s defined twice", c->t.s);
		lex(c);
		c->nloc = c->maxl = 0;
		want(c, "(");
		while (!is(c, ")")) {
			if (c->nloc)
				want(c, ",");
			if (c->t.k != TNAME)
				cerr(c, "expected a name");
			newname(c, c->t.s);
			setloc(c, c->t.s);
			lex(c);
		}
		lex(c);
		if (v->f[i].np >= 0 && v->f[i].np != c->nloc)
			cerr(c, "%s was called with %d arguments", v->f[i].name, v->f[i].np);
		v->f[i].np = c->nloc;
		v->f[i].entry = v->nc;
		c->infn = 1;
		block(c);
		emit(c, ONUM, knum(c, 0));
		emit(c, ORET, 0);
		c->infn = 0;
		v->f[i].nl = c->maxl;
	} else if (acc_(c, "begin"))
		rule(c, RBEGIN, 0);
	else if (acc_(c, "end"))
		rule(c, REND, 0);
	else if (acc_(c, "every")) {
		d = cnum(c);
		if (!(d >= 0.001 && d < 1e9))
			cerr(c, "bad period");
		rule(c, RTIMER, d);
	} else
		rule(c, RRULE, 0);
}

static struct vm *
vmnew(void)
{
	struct vm *v = xalloc(sizeof *v);

	v->k = xalloc(KMAX * sizeof *v->k);
	v->sk = xalloc(KMAX * sizeof *v->sk);
	v->c = xalloc(IMAX * sizeof *v->c);
	v->budget = 100000;
	strcpy(v->src, "run");
	return v;
}

void
vmfree(struct vm *v)
{
	int i;

	if (!v)
		return;
	for (i = 0; i < v->nsk; i++)
		free(v->sk[i]);
	for (i = 0; i < INST; i++) {
		free(v->w[i].t);
		free(v->w[i].x);
		free(v->b[i]);
	}
	free(v->k);
	free(v->sk);
	free(v->c);
	free(v->am);
	free(v);
}

static char vmerr[256];

const char *
vmerror(void)
{
	return vmerr;
}

static void
vmstart(struct vm *v)
{
	int i;

	for (i = 0; i < INST; i++)
		v->bl[i] = 3600, v->bw[i] = 86400;
	memcpy(v->g, v->gi, sizeof v->g);
	free(v->am);
	v->am = xalloc((v->atot + 1) * sizeof *v->am);
}

struct vm *
vmload(const char *src, size_t n, const char *name, int ex)
{
	struct comp *c = xalloc(sizeof *c);
	struct vm *v = vmnew();
	char *x = 0;
	int i, a, b;

	c->v = v;
	c->name = name;
	c->line = 1;
	c->expr = ex != 0;
	if (ex == 2 && src[strspn(src, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789")] == 0 && (*src < '0' || *src > '9') && strlen(src) < 64 && strpbrk(src, "0123456789") != src + 1) {
		static const char *const own[] = {"src", "key", "time", "nf"};
		for (i = 0; i < LEN(own) && strcmp(own[i], src); i++)
			;
		if (i == LEN(own)) {
			x = xalloc(80);
			sprintf(x, "@%s", src);
			src = x;
			n = strlen(x);
		}
	}
	if (!x && ex && *src && src[strspn(src, "f0123456789-,")] == 0 && strpbrk(src, "0123456789") && src[strlen(src) - 1] != ',') {
		char *e;
		const char *p = src;
		x = xalloc(4096);
		while (*p && strlen(x) < 4000) {
			if (*p == 'f')
				p++;
			a = b = (int)strtol(p, &e, 10);
			if (e == p)
				break;
			p = e;
			if (*p == '-') {
				p++;
				if (*p == 'f')
					p++;
				b = (int)strtol(p, &e, 10);
				p = e;
			}
			for (; a <= b && a <= FMAX && strlen(x) < 4000; a++)
				sprintf(x + strlen(x), ex == 2 ? "%s@%d" : "%sf%d", x[0] ? "," : "", a);
			if (*p == ',')
				p++;
		}
		src = x;
		n = strlen(x);
	}
	c->p = src;
	c->e = src + n;
	if (setjmp(c->j)) {
		strcpy(vmerr, c->err);
		vmfree(v);
		free(c);
		free(x);
		return 0;
	}
	lex(c);
	if (ex) {
		do {
			if (v->nr == 32)
				cerr(c, "too many expressions");
			v->r[v->nr].kind = REXPR;
			v->r[v->nr++].entry = v->nc;
			expr(c);
			emit(c, OHALT, 0);
		} while (acc_(c, ","));
		if (c->t.k != TEOF)
			cerr(c, "unexpected %s", c->t.s);
	} else
		while (c->t.k != TEOF)
			item(c);
	for (i = 0; i < v->nf; i++)
		if (v->f[i].entry < 0)
			cerr(c, "function %s is not defined", v->f[i].name);
	free(c);
	free(x);
	vmstart(v);
	return v;
}

static const char *
intern(struct vm *v, const char *s, size_t n)
{
	char *p;

	if (v->tn + n + 1 > TMAX)
		return 0;
	p = v->tmp + v->tn;
	memcpy(p, s, n);
	p[n] = 0;
	v->tn += n + 1;
	return p;
}

static int
fidx(struct vm *v, const char *name)
{
	const char *key, *p;
	int i, k;
	size_t n = strlen(name), l;

	if (!v->rec)
		return -1;
	key = v->rec->f[2];
	k = ridx(key, name);
	if (k >= 0)
		return k;
	for (i = 0; i < v->nl; i++)
		if (!strcmp(v->l[i].key, key)) {
			for (p = v->l[i].names, k = 3; *p; k++) {
				l = strcspn(p, ",");
				if (l == n && !memcmp(p, name, n))
					return k;
				p += l;
				if (*p)
					p++;
			}
		}
	return -1;
}

void
vmlabel(struct vm *v, const struct rec *r)
{
	int i;

	if (!riskey(r, "label") || r->nf < 5)
		return;
	for (i = 0; i < v->nl && strcmp(v->l[i].key, r->f[3]); i++)
		;
	if (i == LEN(v->l))
		return;
	if (i == v->nl)
		v->nl++;
	scpy(v->l[i].key, r->f[3], sizeof v->l[i].key);
	scpy(v->l[i].names, r->f[4], sizeof v->l[i].names);
}

static void
numout(char *b, double d)
{
	if (isnan(d))
		strcpy(b, "-");
	else if (isinf(d))
		strcpy(b, d > 0 ? "inf" : "-inf");
	else if (d == floor(d) && fabs(d) < 1e15)
		sprintf(b, "%.0f", d == 0 ? 0 : d);
	else
		sprintf(b, "%.10g", d);
}

#define ERR(...) do { snprintf(v->err, sizeof v->err, __VA_ARGS__); return -1; } while (0)

static int
bfmt(struct vm *v, struct val *a, int n, struct val *r)
{
	const char *f = a[0].s;
	char o[2048], sp[40];
	int k = 1, m, on = 0, x;

	if (!f)
		ERR("fmt needs a string");
	while (*f && on < (int)sizeof o - 1) {
		if (*f != '%') {
			o[on++] = *f++;
			continue;
		}
		if (f[1] == '%') {
			o[on++] = '%';
			f += 2;
			continue;
		}
		m = 1 + (int)strspn(f + 1, "-+ #0");
		m += (int)strspn(f + m, "0123456789");
		if (f[m] == '.')
			m += 1 + (int)strspn(f + m + 1, "0123456789");
		if (m > 12 || !f[m] || !strchr("diuxfegsc", f[m]))
			ERR("bad conversion in fmt");
		if (k >= n)
			ERR("too few arguments for fmt");
		memcpy(sp, f, m);
		sp[m] = 0;
		if (f[m] == 's') {
			strcat(sp, "s");
			if (a[k].s)
				x = snprintf(o + on, sizeof o - on, sp, a[k].s);
			else {
				char b[64];
				numout(b, a[k].d);
				x = snprintf(o + on, sizeof o - on, sp, b);
			}
		} else {
			if (a[k].s)
				ERR("string given for a number in fmt");
			if (isnan(a[k].d)) {
				sp[m - (m > 1 && strchr(sp, '.') ? (int)strlen(strchr(sp, '.')) : 0)] = 0;
				strcat(sp, "s");
				x = snprintf(o + on, sizeof o - on, sp, "-");
			} else if (strchr("feg", f[m])) {
				sp[m] = f[m];
				sp[m + 1] = 0;
				x = snprintf(o + on, sizeof o - on, sp, a[k].d);
			} else if (f[m] == 'c') {
				strcat(sp, "c");
				x = snprintf(o + on, sizeof o - on, sp, (int)(a[k].d >= 32 && a[k].d < 127 ? a[k].d : '?'));
			} else {
				if (fabs(a[k].d) > 9e18)
					ERR("number too large for fmt");
				strcat(sp, "ll");
				sp[m + 2] = f[m];
				sp[m + 3] = 0;
				x = snprintf(o + on, sizeof o - on, sp, (long long)a[k].d);
			}
		}
		if (x < 0 || on + x >= (int)sizeof o)
			ERR("fmt result too long");
		on += x;
		k++;
		f += m + 1;
	}
	r->s = intern(v, o, on);
	if (!r->s)
		ERR("string space exhausted");
	return 0;
}

static int
outrec(struct vm *v, const char *key, struct val *a, int n)
{
	char o[LMAX], b[32], nb[64];
	int on, i;

	if (++v->emits > EMAX_)
		ERR("too many records emitted");
	if (!okname(key))
		ERR("bad key");
	on = snprintf(o, sizeof o, "%s\t%s\t%s", tfmt(b, v->hast ? v->t : 0), v->src, key);
	for (i = 0; i < n; i++) {
		const char *s = a[i].s;
		size_t l;
		if (on + 70 > LMAX)
			ERR("record too long");
		o[on++] = '\t';
		if (!s) {
			numout(nb, a[i].d);
			strcpy(o + on, nb);
		} else {
			l = strlen(s);
			if (esc(o + on, sizeof o - on - 2, s, l) < l)
				ERR("record too long");
		}
		on += strlen(o + on);
	}
	o[on++] = '\n';
	fwrite(o, 1, on, stdout);
	return 0;
}

static int
winpush(struct vm *v, struct win *w, double x, int64_t len)
{
	int i, n;

	while (w->n && w->t[w->head] <= v->t - len) {
		w->sum -= w->x[w->head];
		w->head = (w->head + 1) % w->cap;
		w->n--;
	}
	if (!w->n)
		w->sum = 0;
	if (w->n == w->cap) {
		int64_t *t;
		double *y;
		n = w->cap ? w->cap * 2 : 64;
		if (n > WMAX)
			ERR("sliding window full");
		t = xalloc(n * sizeof *t);
		y = xalloc(n * sizeof *y);
		for (i = 0; i < w->n; i++) {
			t[i] = w->t[(w->head + i) % w->cap];
			y[i] = w->x[(w->head + i) % w->cap];
		}
		free(w->t);
		free(w->x);
		w->t = t;
		w->x = y;
		w->cap = n;
		w->head = 0;
	}
	i = (w->head + w->n++) % w->cap;
	w->t[i] = v->t;
	w->x[i] = x;
	w->sum += x;
	return 0;
}

static double
cacheh(struct vm *v, const double *a, int n)
{
	double k[6] = {0};
	int i;

	for (i = 0; i < n; i++)
		k[i] = a[i];
	k[5] = n;
	for (i = 0; i < 8; i++)
		if (!memcmp(v->ca[i], k, sizeof k))
			return v->cv[i];
	i = v->cn++ % 8;
	memcpy(v->ca[i], k, sizeof k);
	return v->cv[i] = seqh(a[0], a[1], a[2], n == 5 ? log(a[4]) : 0, a[3]);
}

static int
builtin(struct vm *v, int f, struct val *a, int n, struct val *r, long *cost)
{
	double d[8] = {0};
	int i, id = 0;
	int64_t row, col;

	r->s = 0;
	r->d = 0;
	if (f < BFMT) {
		for (i = 0; i < n && i < 8; i++) {
			if (a[i].s)
				ERR("%s needs numbers", bis[f].n);
			d[i] = a[i].d;
		}
		if (f >= BSSUM && f <= BSTATP) {
			if (!(d[0] >= 0 && d[0] < INST) || d[0] != floor(d[0]))
				ERR("%s: instance must be 0 to %d", bis[f].n, INST - 1);
			id = (int)d[0];
		}
	}
	switch (f) {
	case BABS: r->d = fabs(d[0]); break;
	case BCEIL: r->d = ceil(d[0]); break;
	case BFLOOR: r->d = floor(d[0]); break;
	case BROUND: r->d = floor(d[0] + 0.5); break;
	case BINT: r->d = trunc(d[0]); break;
	case BSQRT: r->d = sqrt(d[0]); break;
	case BEXP: r->d = exp(d[0]); break;
	case BLN: r->d = log(d[0]); break;
	case BLOG10: r->d = log10(d[0]); break;
	case BSIN: r->d = sin(d[0]); break;
	case BCOS: r->d = cos(d[0]); break;
	case BTAN: r->d = tan(d[0]); break;
	case BATAN2: r->d = atan2(d[0], d[1]); break;
	case BPOW: r->d = pow(d[0], d[1]); break;
	case BMIN: r->d = isnan(d[0]) || isnan(d[1]) ? NAN : d[0] < d[1] ? d[0] : d[1]; break;
	case BMAX: r->d = isnan(d[0]) || isnan(d[1]) ? NAN : d[0] > d[1] ? d[0] : d[1]; break;
	case BISNAN: r->d = isnan(d[0]) != 0; break;
	case BNAN: r->d = NAN; break;
	case BPPMF: r->d = ppmf(d[0], d[1]); *cost += 20; break;
	case BPCDF: r->d = pcdf(d[0], d[1]); *cost += 100; break;
	case BPQUANT: r->d = pquant(d[0], d[1]); *cost += 1000; break;
	case BPLO: r->d = plo(d[0], d[1]); *cost += 1000; break;
	case BPHI: r->d = phi(d[0], d[1]); *cost += 1000; break;
	case BGAMP: r->d = gamp(d[0], d[1]); *cost += 100; break;
	case BGAMQ: r->d = gamq(d[0], d[1]); *cost += 100; break;
	case BGAMINV: r->d = gaminv(d[0], d[1]); *cost += 1000; break;
	case BCHI2Q: r->d = chi2q(d[0], d[1]); *cost += 1000; break;
	case BNORMQ: r->d = normq(d[0]); *cost += 100; break;
	case BBETAI: r->d = betai(d[0], d[1], d[2]); *cost += 100; break;
	case BPRATIO: r->d = pratio(d[0], d[1], d[2], d[3]); *cost += 100; break;
	case BCRIT: r->d = crit(d[0], d[1], d[2], d[3]); *cost += 100; break;
	case BDLIM: r->d = dlim(d[0], d[1], d[2], d[3], d[4]); *cost += 100; break;
	case BDTCORR: r->d = dtcorr(d[0], d[1], d[2] != 0); *cost += 100; break;
	case BVERDICT: r->s = verds[verdict(d[0], d[1], d[2], d[3], d[4])]; *cost += 200; break;
	case BCUSUMH: r->d = cacheh(v, d, 4); *cost += 5000; break;
	case BSPRTH: r->d = cacheh(v, d, 5); *cost += 5000; break;
	case BSSUM:
		if (!(d[2] > 0 && d[2] < 1e12) || isnan(d[1]))
			ERR("ssum: bad argument");
		if (winpush(v, &v->w[id], d[1], llround(d[2] * 1000)))
			return -1;
		r->d = v->w[id].sum;
		break;
	case BSCNT: r->d = v->w[id].n; break;
	case BTSUM: {
		struct win *w = &v->w[id];
		int64_t k, p;
		if (!(d[2] >= 0.001 && d[2] < 1e12) || isnan(d[1]))
			ERR("tsum: bad argument");
		p = llround(d[2] * 1000);
		k = v->t >= 0 ? v->t / p : -((-v->t + p - 1) / p);
		if (!w->tv || k != w->tk) {
			w->tprev = w->tv && k == w->tk + 1 ? w->tsum : NAN;
			w->tsum = 0;
			w->tn = 0;
			w->tk = k;
			w->tv = 1;
		}
		w->tsum += d[1];
		w->tn++;
		r->d = w->tsum;
		break;
	}
	case BTCNT: r->d = v->w[id].tn; break;
	case BTPREV: r->d = v->w[id].tv ? v->w[id].tprev : NAN; break;
	case BBASECFG:
		if (!(d[1] > 0) || !(d[2] > 0))
			ERR("basecfg: bad argument");
		v->bl[id] = d[1];
		v->bw[id] = d[2];
		free(v->b[id]);
		v->b[id] = 0;
		break;
	case BBASE: case BBASEN: case BBASEUS: case BBASEST:
		if (!v->b[id]) {
			v->b[id] = xalloc(sizeof *v->b[id]);
			baseinit(v->b[id], 60, v->bl[id], v->bw[id], 0.001);
		}
		if (f == BBASE) {
			if (!(d[1] >= 0 && d[1] < 1e15) || !(d[2] > 0 && d[2] < 1e18))
				ERR("base: bad argument");
			basefeed(v->b[id], (int64_t)d[1], (int64_t)d[2]);
			r->d = baserate(v->b[id]);
		} else
			r->d = f == BBASEN ? (double)v->b[id]->n : f == BBASEUS ? (double)v->b[id]->us : v->b[id]->st;
		*cost += 50;
		break;
	case BCUSUM: case BSPRT: {
		int k = f == BSPRT;
		struct seq *q = &v->q[k][id];
		double lo = k ? log(d[5]) : 0, h = d[k ? 6 : 5];
		if (!(d[1] >= 0 && d[1] < 1e15) || !(d[2] > 0 && d[2] < 1e18) || !(d[3] > 0) || !(d[4] > 1) || !(h > 0))
			ERR("%s: bad argument", bis[f].n);
		if (!v->qi[k][id]) {
			seqinit(q, d[3], d[4], lo, h);
			v->qi[k][id] = 1;
		}
		q->r0 = d[3];
		q->ratio = d[4];
		q->lr = log(d[4]);
		q->lo = lo;
		q->h = h;
		r->d = seqfeed(q, (int64_t)d[1], (int64_t)d[2]);
		break;
	}
	case BSTATS: r->d = v->q[0][id].last; break;
	case BSTATP: r->d = v->q[1][id].last; break;
	case BCROW: case BCCOL:
		if (!(d[n - 1] >= 1) || isnan(d[0]) || isnan(d[1])) {
			r->d = NAN;
			break;
		}
		cellof(d[0], f == BCCOL ? d[1] : 0, d[n - 1], &row, &col);
		r->d = (double)(f == BCROW ? row : col);
		break;
	case BCLAT: r->d = d[1] >= 1 && fabs(d[0]) < 1e9 ? celllat((int64_t)d[0], d[1]) : NAN; break;
	case BCLON: r->d = d[2] >= 1 && fabs(d[0]) < 1e9 && fabs(d[1]) < 1e9 ? celllon((int64_t)d[0], (int64_t)d[1], d[2]) : NAN; break;
	case BGDIST: r->d = gdist(d[0], d[1], d[2], d[3]); break;
	case BFMT: *cost += 20; return bfmt(v, a, n, r);
	case BEMIT:
		if (!a[0].s)
			ERR("emit needs a key");
		*cost += 10;
		return outrec(v, a[0].s, a + 1, n - 1);
	case BALERT:
		*cost += 10;
		return outrec(v, "alert", a, n);
	case BDRAW:
		*cost += 10;
		return outrec(v, "draw", a, n);
	case BPRINT: {
		char b[64];
		if (++v->emits > EMAX_)
			ERR("too many records emitted");
		for (i = 0; i < n; i++) {
			if (!a[i].s)
				numout(b, a[i].d);
			fputs(a[i].s ? a[i].s : b, stdout);
			putchar(i + 1 < n ? '\t' : '\n');
		}
		if (!n)
			putchar('\n');
		break;
	}
	case BPASS:
		if (!v->rec)
			ERR("pass: no record");
		if (++v->emits > EMAX_)
			ERR("too many records emitted");
		rput(stdout, v->rec);
		break;
	default:
		ERR("bad built-in");
	}
	return 0;
}

static int
truth(const struct val *a)
{
	return a->s ? *a->s != 0 : a->d != 0 && !isnan(a->d);
}

static int
vexec(struct vm *v, int pc, int nl)
{
	struct val *s = v->st, x;
	struct { int pc, fp; } fr[CMAX];
	int nfr = 0, fp = 0, sp, op, a, i, n;
	long left = v->budget;
	uint32_t in;
	double p, q;

	v->tn = 0;
	v->emits = 0;
	for (sp = 0; sp < nl; sp++) {
		s[sp].s = 0;
		s[sp].d = 0;
	}
	for (;;) {
		if (--left < 0)
			ERR("budget of %ld instructions exceeded", v->budget);
		if (pc < 0 || pc >= v->nc)
			ERR("program counter out of range");
		in = v->c[pc++];
		op = in & 255;
		a = (int)(in >> 8);
		if (sp > SMAX - 4)
			ERR("stack overflow");
#define NEED(k) if (sp - fp < (k)) ERR("stack underflow")
#define NUMS(k) do { NEED(k); for (i = 1; i <= (k); i++) if (s[sp - i].s) ERR("string used as a number"); } while (0)
		switch (op) {
		case OHALT: v->sp = sp; return 0;
		case ONEXT: v->sp = sp; return 1;
		case ONUM:
			if (a >= v->nk)
				ERR("bad constant");
			s[sp].s = 0;
			s[sp++].d = v->k[a];
			break;
		case OSTR:
			if (a >= v->nsk)
				ERR("bad constant");
			s[sp++].s = v->sk[a];
			break;
		case OPOP: NEED(1); sp--; break;
		case ODUP: NEED(1); s[sp] = s[sp - 1]; sp++; break;
		case OLDG:
			if (a >= v->ng)
				ERR("bad global");
			s[sp].s = 0;
			s[sp++].d = v->g[a];
			break;
		case OSTG:
			NUMS(1);
			if (a >= v->ng)
				ERR("bad global");
			v->g[a] = s[--sp].d;
			break;
		case OLDL:
			if (fp + a >= sp)
				ERR("bad local");
			s[sp] = s[fp + a];
			sp++;
			break;
		case OSTL:
			NUMS(1);
			if (fp + a >= sp - 1)
				ERR("bad local");
			s[fp + a] = s[sp - 1];
			sp--;
			break;
		case OLDA: case OSTA:
			n = op == OSTA ? 2 : 1;
			NUMS(n);
			if (a >= v->na)
				ERR("bad array");
			p = s[sp - n].d;
			if (!(p > -1 && p < v->as[a]))
				ERR("index %g outside array of %d", p, v->as[a]);
			if (op == OLDA)
				s[sp - 1].d = v->am[v->ao[a] + (int)p];
			else {
				v->am[v->ao[a] + (int)p] = s[sp - 1].d;
				sp -= 2;
			}
			break;
		case OFLD: case OSFLD:
			NUMS(1);
			p = s[sp - 1].d;
			i = p >= 1 && p <= FMAX ? (int)p - 1 : -1;
			goto field;
		case OFLDN: case OSFLDN:
			if (a >= v->nsk)
				ERR("bad constant");
			i = fidx(v, v->sk[a]);
			sp++;
		field:
			if (op == OFLD || op == OFLDN) {
				s[sp - 1].s = 0;
				s[sp - 1].d = v->rec ? rnum(v->rec, i) : NAN;
			} else {
				char b[LMAX];
				size_t l;
				if (!v->rec || i < 0 || i >= v->rec->nf)
					s[sp - 1].s = "";
				else if (!strchr(v->rec->f[i], '\\'))
					s[sp - 1].s = v->rec->f[i];
				else {
					l = unesc(b, sizeof b, v->rec->f[i]);
					for (n = 0; n < (int)l; n++)
						if (!b[n])
							b[n] = ' ';
					if (!(s[sp - 1].s = intern(v, b, l)))
						ERR("string space exhausted");
				}
			}
			break;
		case OTIM:
			s[sp].s = 0;
			s[sp++].d = v->hast ? v->t / 1000.0 : NAN;
			break;
		case ONF:
			s[sp].s = 0;
			s[sp++].d = v->rec ? v->rec->nf : 0;
			break;
		case OADD: case OSUB: case OMUL: case ODIV: case OMOD: case OPOW:
			NUMS(2);
			q = s[--sp].d;
			p = s[sp - 1].d;
			s[sp - 1].d = op == OADD ? p + q : op == OSUB ? p - q : op == OMUL ? p * q : op == ODIV ? p / q : op == OMOD ? fmod(p, q) : pow(p, q);
			break;
		case ONEG: NUMS(1); s[sp - 1].d = -s[sp - 1].d; break;
		case ONOT: case OBOOL:
			NEED(1);
			i = truth(&s[sp - 1]);
			s[sp - 1].s = 0;
			s[sp - 1].d = op == ONOT ? !i : i;
			break;
		case OEQ: case ONE:
			NEED(2);
			if (!s[sp - 1].s != !s[sp - 2].s)
				ERR("string compared with a number");
			i = s[sp - 1].s ? !strcmp(s[sp - 1].s, s[sp - 2].s) : s[sp - 1].d == s[sp - 2].d;
			if (op == ONE)
				i = s[sp - 1].s ? !i : s[sp - 1].d < s[sp - 2].d || s[sp - 1].d > s[sp - 2].d;
			sp--;
			s[sp - 1].s = 0;
			s[sp - 1].d = i;
			break;
		case OLT: case OLE: case OGT: case OGE:
			NUMS(2);
			q = s[--sp].d;
			p = s[sp - 1].d;
			s[sp - 1].d = op == OLT ? p < q : op == OLE ? p <= q : op == OGT ? p > q : p >= q;
			break;
		case OHAS:
			NEED(2);
			if (!s[sp - 1].s || !s[sp - 2].s)
				ERR("~ needs strings");
			i = strstr(s[sp - 2].s, s[sp - 1].s) != 0;
			sp--;
			s[sp - 1].s = 0;
			s[sp - 1].d = i;
			break;
		case OJMP: pc = a; break;
		case OJZ: NEED(1); if (!truth(&s[--sp])) pc = a; break;
		case OANDJ: case OORJ:
			NEED(1);
			i = truth(&s[sp - 1]);
			if (i == (op == OORJ)) {
				s[sp - 1].s = 0;
				s[sp - 1].d = i;
				pc = a;
			} else
				sp--;
			break;
		case OCALL:
			if (a >= v->nf)
				ERR("bad function");
			NUMS(v->f[a].np);
			if (nfr == CMAX)
				ERR("call depth of %d exceeded", CMAX);
			if (sp + v->f[a].nl + 4 > SMAX)
				ERR("stack overflow");
			fr[nfr].pc = pc;
			fr[nfr++].fp = fp;
			fp = sp - v->f[a].np;
			for (i = v->f[a].np; i < v->f[a].nl; i++) {
				s[sp].s = 0;
				s[sp++].d = 0;
			}
			pc = v->f[a].entry;
			break;
		case ORET:
			NEED(1);
			if (!nfr)
				ERR("return outside a function");
			x = s[sp - 1];
			sp = fp;
			s[sp++] = x;
			pc = fr[--nfr].pc;
			fp = fr[nfr].fp;
			break;
		case OBI:
			n = a >> 8;
			i = a & 255;
			if (i >= BNUMF || n < bis[i].lo || n > bis[i].hi)
				ERR("bad built-in");
			NEED(n);
			{
				long cost = 0;
				x.s = 0;
				x.d = 0;
				if (builtin(v, i, s + sp - n, n, &x, &cost))
					return -1;
				left -= cost;
			}
			sp -= n;
			s[sp++] = x;
			break;
		default: ERR("bad instruction %d", op);
		}
	}
}

int
vmexpr(struct vm *v, const struct rec *r, double *out, char (*s)[64], int max)
{
	int i;
	struct val *x;

	v->rec = r;
	v->t = r->t;
	v->hast = 1;
	for (i = 0; i < v->nr && i < max; i++) {
		out[i] = NAN;
		if (s)
			s[i][0] = 0;
		if (vexec(v, v->r[i].entry, 0) < 0 || v->sp != 1)
			continue;
		x = &v->st[0];
		if (x->s) {
			out[i] = fnum(x->s);
			if (s)
				scpy(s[i], x->s, 64);
		} else {
			out[i] = x->d;
			if (s)
				numout(s[i], x->d);
		}
	}
	return i;
}

int
vmbool(struct vm *v, const struct rec *r)
{
	v->rec = r;
	v->t = r->t;
	v->hast = 1;
	return vexec(v, v->r[0].entry, 0) == 0 && v->sp == 1 && truth(&v->st[0]);
}

int
vmset(struct vm *v, const char *kv)
{
	const char *e = strchr(kv, '=');
	char n[32];
	int i;

	if (!e || e - kv > 31 || e == kv)
		return -1;
	memcpy(n, kv, e - kv);
	n[e - kv] = 0;
	i = fglob(v, n);
	if (i < 0)
		return -1;
	v->gi[i] = v->g[i] = num(e + 1);
	return 0;
}

static void p8(FILE *f, unsigned x) { putc(x & 255, f); }
static void p16(FILE *f, unsigned x) { p8(f, x); p8(f, x >> 8); }
static void p32(FILE *f, uint32_t x) { p16(f, x & 65535); p16(f, x >> 16); }
static void
pd(FILE *f, double d)
{
	uint64_t u;

	memcpy(&u, &d, 8);
	p32(f, (uint32_t)u);
	p32(f, (uint32_t)(u >> 32));
}

static void
vmsave(struct vm *v, FILE *f)
{
	int i;

	fputs("RSVM", f);
	p16(f, 1);
	p16(f, 0);
	p32(f, v->budget);
	p32(f, v->nk);
	p32(f, v->nsk);
	p32(f, v->ng);
	p32(f, v->na);
	p32(f, v->nf);
	p32(f, v->nr);
	p32(f, v->nc);
	for (i = 0; i < v->nk; i++)
		pd(f, v->k[i]);
	for (i = 0; i < v->nsk; i++) {
		p16(f, strlen(v->sk[i]));
		fputs(v->sk[i], f);
	}
	for (i = 0; i < v->ng; i++) {
		pd(f, v->gi[i]);
		p8(f, strlen(v->gn[i]));
		fputs(v->gn[i], f);
	}
	for (i = 0; i < v->na; i++)
		p32(f, v->as[i]);
	for (i = 0; i < v->nf; i++) {
		p32(f, v->f[i].entry);
		p16(f, v->f[i].np);
		p16(f, v->f[i].nl);
	}
	for (i = 0; i < v->nr; i++) {
		p8(f, v->r[i].kind);
		p32(f, v->r[i].entry);
		p16(f, v->r[i].nl);
		pd(f, v->r[i].per);
	}
	for (i = 0; i < v->nc; i++)
		p32(f, v->c[i]);
}

struct rd {
	const unsigned char *p, *e;
	int bad;
};

static uint32_t
g8(struct rd *r, int n)
{
	uint32_t x = 0;
	int i;

	if (r->e - r->p < n) {
		r->bad = 1;
		return 0;
	}
	for (i = 0; i < n; i++)
		x |= (uint32_t)*r->p++ << (8 * i);
	return x;
}

static double
gd(struct rd *r)
{
	uint64_t u = g8(r, 4);
	double d;

	u |= (uint64_t)g8(r, 4) << 32;
	memcpy(&d, &u, 8);
	return d;
}

static struct vm *
vmbin(const char *b, size_t n)
{
	struct rd r;
	struct vm *v;
	uint32_t c[7], i, l, op, a;
	static const uint32_t max[] = {KMAX, KMAX, GMAX, AMAX, FNM, RMAX, IMAX};

	r.p = (const unsigned char *)b + 4;
	r.e = (const unsigned char *)b + n;
	r.bad = 0;
	if (g8(&r, 2) != 1) {
		strcpy(vmerr, "unknown bytecode version");
		return 0;
	}
	g8(&r, 2);
	v = vmnew();
	v->budget = g8(&r, 4);
	for (i = 0; i < 7; i++) {
		c[i] = g8(&r, 4);
		if (c[i] > max[i])
			r.bad = 1;
	}
	if (r.bad || v->budget < 1 || v->budget > 1000000000)
		goto bad;
	for (; v->nk < (int)c[0]; v->nk++)
		v->k[v->nk] = gd(&r);
	for (; v->nsk < (int)c[1] && !r.bad; v->nsk++) {
		l = g8(&r, 2);
		if (r.bad || (size_t)(r.e - r.p) < l)
			goto bad;
		v->sk[v->nsk] = xalloc(l + 1);
		memcpy(v->sk[v->nsk], r.p, l);
		r.p += l;
	}
	for (; v->ng < (int)c[2] && !r.bad; v->ng++) {
		v->gi[v->ng] = gd(&r);
		l = g8(&r, 1);
		if (r.bad || l > 31 || (size_t)(r.e - r.p) < l)
			goto bad;
		memcpy(v->gn[v->ng], r.p, l);
		r.p += l;
	}
	for (; v->na < (int)c[3] && !r.bad; v->na++) {
		l = g8(&r, 4);
		if (l < 1 || l > AELM || v->atot + l > AELM)
			goto bad;
		v->as[v->na] = l;
		v->ao[v->na] = v->atot;
		v->atot += l;
	}
	for (; v->nf < (int)c[4] && !r.bad; v->nf++) {
		v->f[v->nf].entry = g8(&r, 4);
		v->f[v->nf].np = g8(&r, 2);
		v->f[v->nf].nl = g8(&r, 2);
		if ((uint32_t)v->f[v->nf].entry >= c[6] || v->f[v->nf].nl > LOCM || v->f[v->nf].np > v->f[v->nf].nl)
			goto bad;
	}
	for (; v->nr < (int)c[5] && !r.bad; v->nr++) {
		v->r[v->nr].kind = g8(&r, 1);
		v->r[v->nr].entry = g8(&r, 4);
		v->r[v->nr].nl = g8(&r, 2);
		v->r[v->nr].per = gd(&r);
		if (v->r[v->nr].kind > RRULE || (uint32_t)v->r[v->nr].entry >= c[6] || v->r[v->nr].nl > LOCM)
			goto bad;
		if (v->r[v->nr].kind == RTIMER && !(v->r[v->nr].per >= 0.001 && v->r[v->nr].per < 1e9))
			goto bad;
	}
	for (; v->nc < (int)c[6] && !r.bad; v->nc++) {
		v->c[v->nc] = g8(&r, 4);
		op = v->c[v->nc] & 255;
		a = v->c[v->nc] >> 8;
		if (op >= ONOPS || (op == ONUM && a >= c[0]) || ((op == OSTR || op == OFLDN || op == OSFLDN) && a >= c[1]) ||
			((op == OLDG || op == OSTG) && a >= c[2]) || ((op == OLDA || op == OSTA) && a >= c[3]) ||
			(op == OCALL && a >= c[4]) || (op >= OJMP && op <= OORJ && a >= c[6]) || ((op == OLDL || op == OSTL) && a >= LOCM))
			goto bad;
	}
	if (r.bad || r.p != r.e)
		goto bad;
	vmstart(v);
	return v;
bad:
	strcpy(vmerr, "damaged bytecode");
	vmfree(v);
	return 0;
}

struct vm *
vmfile(const char *path)
{
	FILE *f = strcmp(path, "-") ? fopen(path, "rb") : stdin;
	char *b;
	size_t n, cap = 2 << 20;
	struct vm *v;

	if (!f) {
		snprintf(vmerr, sizeof vmerr, "%s: %s", path, strerror(errno));
		return 0;
	}
	b = xalloc(cap);
	n = fread(b, 1, cap, f);
	if (f != stdin)
		fclose(f);
	if (n == cap) {
		snprintf(vmerr, sizeof vmerr, "%s: too large", path);
		free(b);
		return 0;
	}
	v = n > 4 && !memcmp(b, "RSVM", 4) ? vmbin(b, n) : vmload(b, n, path, 0);
	free(b);
	return v;
}

static void
dis(struct vm *v)
{
	static const char *kn[] = {"begin", "end", "every", "rule"};
	int i, j, op, a;

	printf("budget %ld\n", v->budget);
	for (i = 0; i < v->ng; i++)
		printf("global %d %s = %.10g\n", i, v->gn[i], v->gi[i]);
	for (i = 0; i < v->na; i++)
		printf("array %d %s[%d]\n", i, v->an[i], v->as[i]);
	for (i = 0; i < v->nc; i++) {
		for (j = 0; j < v->nf; j++)
			if (v->f[j].entry == i)
				printf("fn %d %s: %d parameters, %d locals\n", j, v->f[j].name, v->f[j].np, v->f[j].nl);
		for (j = 0; j < v->nr; j++)
			if (v->r[j].entry == i) {
				printf("%s", kn[v->r[j].kind]);
				if (v->r[j].kind == RTIMER)
					printf(" %g", v->r[j].per);
				printf(" %d: %d locals\n", j, v->r[j].nl);
			}
		op = v->c[i] & 255;
		a = (int)(v->c[i] >> 8);
		printf("%6d  %-5s", i, ops[op]);
		if (op == ONUM)
			printf(" %d\t; %.10g", a, v->k[a]);
		else if (op == OSTR || op == OFLDN || op == OSFLDN) {
			char e[2100];
			esc(e, sizeof e, v->sk[a], strlen(v->sk[a]));
			printf(" %d\t; \"%s\"", a, e);
		} else if (op == OLDG || op == OSTG)
			printf(" %d\t; %s", a, v->gn[a]);
		else if (op == OCALL)
			printf(" %d\t; %s", a, v->f[a].name);
		else if (op == OBI)
			printf(" %d\t; %s/%d", a, (a & 255) < BNUMF ? bis[a & 255].n : "?", a >> 8);
		else if ((op >= OLDL && op <= OSTA) || (op >= OJMP && op <= OORJ))
			printf(" %d", a);
		putchar('\n');
	}
}

static const char hcc[] =
	"usage: radscope c [-d] [-o file] <program>\n"
	"compile a program to bytecode; without -d and -o only check it\n"
	"  -o file  write bytecode\n"
	"  -d       disassemble; the program may be source or bytecode\n";

int
cc(int argc, char **argv)
{
	int c, d = 0;
	const char *o = 0;
	struct vm *v;
	FILE *f;

	if (cmdhelp(argc, argv, hcc))
		return EOK;
	while ((c = getopt(argc, argv, "do:h")) != -1)
		switch (c) {
		case 'd': d = 1; break;
		case 'o': o = optarg; break;
		default: usage(hcc);
		}
	if (optind != argc - 1)
		usage(hcc);
	v = vmfile(argv[optind]);
	if (!v)
		die(EFAIL, "%s", vmerr);
	if (o) {
		f = fopen(o, "wb");
		if (!f)
			die(EFAIL, "%s: %s", o, strerror(errno));
		vmsave(v, f);
		if (fclose(f))
			die(EFAIL, "%s: %s", o, strerror(errno));
	}
	if (d)
		dis(v);
	vmfree(v);
	return fin();
}

static const char hrun[] =
	"usage: radscope run [options] <program> < stream\n"
	"run a program, source or bytecode, on a record stream; see doc/vm.md\n"
	"  -n name     source name of emitted records, default run\n"
	"  -v var=x    initial value of a global variable\n"
	"  -b n        instruction budget of each invocation\n"
	"  -e text     the program is the argument, not a file\n"
	"  -A          copy the input records too\n"
	"exit status 1 if any invocation was aborted\n";

static int
inv(struct vm *v, struct rule *r, long *ab)
{
	static const char *kn[] = {"begin", "end", "timer", "rule"};
	int k = vexec(v, r->entry, r->nl);
	char e[256], b[32];

	if (k >= 0)
		return k;
	(*ab)++;
	esc(e, sizeof e, v->err, strlen(v->err));
	printf("%s\t%s\tdiag\t%s:%d\t%s\n", tfmt(b, v->hast ? v->t : 0), v->src, kn[r->kind], (int)(r - v->r), e);
	return 0;
}

int
crun(int argc, char **argv)
{
	static struct lr l;
	static struct rec r;
	struct vm *v;
	const char *name = "run", *prog = 0, *set[64];
	int c, i, k, ns = 0, all = 0;
	long bud = 0, ab = 0;
	int64_t t, best;

	if (cmdhelp(argc, argv, hrun))
		return EOK;
	while ((c = getopt(argc, argv, "n:v:b:e:Ah")) != -1)
		switch (c) {
		case 'n': name = optarg; break;
		case 'v':
			if (ns == LEN(set))
				usage(hrun);
			set[ns++] = optarg;
			break;
		case 'b': bud = (long)inum(optarg); break;
		case 'e': prog = optarg; break;
		case 'A': all = 1; break;
		default: usage(hrun);
		}
	if ((prog ? optind != argc : optind != argc - 1) || !okname(name) || bud < 0)
		usage(hrun);
	v = prog ? vmload(prog, strlen(prog), "program", 0) : vmfile(argv[optind]);
	if (!v)
		die(EFAIL, "%s", vmerr);
	scpy(v->src, name, sizeof v->src);
	if (bud)
		v->budget = bud;
	for (i = 0; i < ns; i++)
		if (vmset(v, set[i]))
			die(EUSE, "no global variable for %s", set[i]);
	for (i = 0; i < v->nr; i++)
		if (v->r[i].kind == RBEGIN)
			inv(v, &v->r[i], &ab);
	lrinit(&l, 0, 0);
	while (rnext(&l, &r) > 0) {
		t = r.t;
		v->rec = 0;
		if (!v->hast)
			for (i = 0; i < v->nr; i++)
				if (v->r[i].kind == RTIMER) {
					int64_t p = llround(v->r[i].per * 1000);
					v->r[i].next = (t >= 0 ? t / p : -((-t + p - 1) / p)) * p + p;
				}
		for (i = 0; i < v->nr; i++)
			if (v->hast && v->r[i].kind == RTIMER) {
				int64_t p = llround(v->r[i].per * 1000), m = (t - v->r[i].next) / p;
				if (t > v->r[i].next && m > 100000) {
					char b[32];
					printf("%s\t%s\tdiag\ttimer:%d\t%lld ticks skipped\n", tfmt(b, v->t), v->src, i, (long long)(m - 100000));
					v->r[i].next += (m - 100000) * p;
				}
			}
		v->hast = 1;
		for (;;) {
			k = -1;
			best = 0;
			for (i = 0; i < v->nr; i++)
				if (v->r[i].kind == RTIMER && v->r[i].next <= t && (k < 0 || v->r[i].next < best)) {
					k = i;
					best = v->r[i].next;
				}
			if (k < 0)
				break;
			v->t = best;
			inv(v, &v->r[k], &ab);
			v->r[k].next += llround(v->r[k].per * 1000);
		}
		v->t = t;
		v->rec = &r;
		vmlabel(v, &r);
		if (all)
			rput(stdout, &r);
		for (i = 0; i < v->nr; i++)
			if (v->r[i].kind == RRULE && inv(v, &v->r[i], &ab) == 1)
				break;
	}
	v->rec = 0;
	for (i = 0; i < v->nr; i++)
		if (v->r[i].kind == REND)
			inv(v, &v->r[i], &ab);
	vmfree(v);
	if (ab)
		warn("%ld invocations aborted", ab);
	return fin() || ab ? EFAIL : EOK;
}

int
vmcount(const struct vm *v)
{
	return v->nr;
}
