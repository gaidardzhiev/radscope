/*
 * Copyright (C) 2026 Ivan Gaydardzhiev
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "rs.h"
#include "accept.h"

int arclist(char ***out, char **args, int n);

double
acc(const char *id)
{
	int i;

	for (i = 0; accept[i].id; i++)
		if (!strcmp(accept[i].id, id))
			return accept[i].v;
	die(EFAIL, "no acceptance threshold %s", id);
	return 0;
}

struct iv {
	int64_t t, us;
	uint32_t n;
	uint32_t seg;
};

struct cnt {
	int64_t t;
	uint32_t n;
};

struct dl {
	uint32_t t, n;
	int s;
};

#define NT 24
struct run {
	char src[64];
	char sim[16];
	struct iv *v;
	long nv, cv;
	double *ia;
	long ni, ci;
	long *brk;
	struct cnt *c;
	long nc, cc;
	struct dl *d;
	long nd, cd;
	int64_t t0, t1, live, pulses;
	double dead, comp, minia, minat;
	int64_t per;
	long polls, missed, dup, tmo, bad, unord, gaps, resets, pdrop, wraps;
	double p99, pmax;
	int np;
	double p99s[4096];
	int64_t offmin, offmax;
	int noff;
	int npass, nfail, nskip;
	int64_t lastt, lastk;
	uint32_t seg;
};

static int
grow(void **p, long n, long *cap, size_t sz)
{
	if (n < *cap)
		return 0;
	*cap = *cap ? *cap * 2 : 4096;
	if (*cap > 200000000)
		die(EFAIL, "run too large");
	*p = realloc(*p, *cap * sz);
	if (!*p)
		die(EFAIL, "out of memory");
	return 1;
}

static void
res(struct run *r, const char *test, int st, const char *fmt, ...)
{
	static const char *n[] = {"FAIL", "PASS", "SKIP", "INFO"};
	va_list ap;

	printf("%s\t%s\t%s\t", n[st], r->src[0] ? r->src : "-", test);
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
	putchar('\n');
	r->nfail += st == 0;
	r->npass += st == 1;
	r->nskip += st == 2;
}

static void
feed(struct run *r, const struct rec *q)
{
	int64_t n, us, k;
	double x;

	if (r->lastt != NOTIME && q->t < r->lastt)
		r->unord++;
	r->lastt = q->t;
	if (riskey(q, "bad")) {
		r->bad += rval(q, "n") > 0 ? (long)rval(q, "n") : 1;
		return;
	}
	if (!r->src[0]) {
		if (!riskey(q, "session") && !riskey(q, "dpc") && !riskey(q, "pulse"))
			return;
		if (riskey(q, "session") && rget(q, "driver") && (!strcmp(rget(q, "driver"), "gps") || !strcmp(rget(q, "driver"), "gpx") || !strcmp(rget(q, "driver"), "cmd")))
			return;
		scpy(r->src, q->f[1], sizeof r->src);
	}
	if (strcmp(r->src, q->f[1]))
		return;
	if (r->t0 == NOTIME)
		r->t0 = q->t;
	r->t1 = q->t;
	if (riskey(q, "session")) {
		if (rget(q, "mode"))
			scpy(r->sim, rget(q, "mode"), sizeof r->sim);
		if (rint64(q, "period_us") > 0)
			r->per = rint64(q, "period_us");
		r->lastk = -1;
		r->seg++;
	} else if (riskey(q, "dpc")) {
		n = rint64(q, "n");
		us = rint64(q, "us");
		if (n < 0 || us <= 0) {
			r->bad++;
			return;
		}
		grow((void **)&r->v, r->nv, &r->cv, sizeof *r->v);
		r->v[r->nv].t = q->t;
		r->v[r->nv].us = us;
		r->v[r->nv].n = (uint32_t)n;
		r->v[r->nv++].seg = r->seg;
		r->live += us;
		r->pulses += n;
		if (rget(q, "st") && !strcmp(rget(q, "st"), "wrap"))
			r->wraps++;
	} else if (riskey(q, "count")) {
		grow((void **)&r->c, r->nc, &r->cc, sizeof *r->c);
		r->c[r->nc].t = q->t;
		r->c[r->nc++].n = (uint32_t)rint64(q, "n");
	} else if (riskey(q, "pulse")) {
		k = rint64(q, "ticks");
		if (k < 0)
			return;
		if (r->lastk >= 0 && k > r->lastk) {
			grow((void **)&r->ia, r->ni, &r->ci, sizeof *r->ia);
			r->ia[r->ni++] = (double)(k - r->lastk);
			if (r->ni == 1 || k - r->lastk < r->minia)
				r->minia = (double)(k - r->lastk);
		}
		r->lastk = k;
	} else if (riskey(q, "pdrop")) {
		r->pdrop += rval(q, "n") > 0 ? (long)rval(q, "n") : 1;
		r->lastk = -1;
	} else if (riskey(q, "diag") && q->nf > 4 && !strcmp(q->f[3], "pulse"))
		r->lastk = -1;
	else if (riskey(q, "gap")) {
		r->gaps++;
		r->seg++;
	} else if (riskey(q, "reset")) {
		r->resets++;
		r->nc = 0;
	} else if (riskey(q, "dup"))
		r->dup++;
	else if (riskey(q, "poll")) {
		r->polls += (long)rval(q, "polls");
		r->missed += (long)rval(q, "missed");
		r->tmo += (long)rval(q, "timeouts");
		x = rval(q, "p99_us");
		if (x >= 0) {
			if (r->np < LEN(r->p99s))
				r->p99s[r->np++] = x;
			if (x > r->p99)
				r->p99 = x;
		}
		x = rval(q, "max_us");
		if (x > r->pmax)
			r->pmax = x;
	} else if (riskey(q, "cfg") && q->nf > 4) {
		if (!strcmp(q->f[3], "tubeDeadTime") && fnum(q->f[4]) >= 0) {
			r->dead = fnum(q->f[4]);
			r->minat = r->ni ? r->minia : INFINITY;
		}
		if (!strcmp(q->f[3], "tubeDeadTimeCompensation"))
			r->comp = fnum(q->f[4]);
	} else if (riskey(q, "devtime")) {
		k = rint64(q, "off_ms");
		if (k == NOTIME)
			return;
		if (!r->noff || k < r->offmin)
			r->offmin = k;
		if (!r->noff || k > r->offmax)
			r->offmax = k;
		r->noff++;
	} else if (riskey(q, "dlog")) {
		grow((void **)&r->d, r->nd, &r->cd, sizeof *r->d);
		r->d[r->nd].s = (int)rint64(q, "sess");
		r->d[r->nd].t = (uint32_t)rint64(q, "devt");
		r->d[r->nd++].n = (uint32_t)rint64(q, "n");
	}
}

static int
dcmp(const void *a, const void *b)
{
	double x = *(const double *)a, y = *(const double *)b;

	return (x > y) - (x < y);
}

static void
tdisp(struct run *r)
{
	static const int len[] = {1, 10, 60, 600, 3600};
	int i;
	long j, k;
	double lam, x, p, q, cmean;
	char nm[32];

	if (!r->nv) {
		res(r, "dispersion", 2, "no dpc records");
		return;
	}
	lam = (double)r->pulses / r->live;
	if (r->dead > 0 && 2 * lam * 1e6 * r->dead > 0.02) {
		res(r, "dispersion", 2, "dead time lowers the variance by %.1f %%, the Poisson hypothesis does not apply", 200 * lam * 1e6 * r->dead);
		return;
	}
	for (i = 0; i < LEN(len); i++) {
		int64_t bn = 0, bu = 0, w = len[i] * 1000000LL - 1000, sn = 0, su = 0;
		uint32_t seg = r->v[0].seg;
		double s2 = 0;
		snprintf(nm, sizeof nm, "dispersion_%d", len[i]);
		for (j = 0; j < r->nv; j++)
			if (r->v[j].us > w + 2000)
				break;
		if (j < r->nv && len[i] < 10) {
			long big = 0;
			for (j = 0; j < r->nv; j++)
				big += r->v[j].us > 2 * w;
			if (big > r->nv / 2) {
				res(r, nm, 2, "records are longer than the interval");
				continue;
			}
		}
		for (j = k = 0; j < r->nv; j++) {
			if (r->v[j].seg != seg) {
				bn = bu = 0;
				seg = r->v[j].seg;
			}
			bn += r->v[j].n;
			bu += r->v[j].us;
			if (bu < w)
				continue;
			sn += bn;
			su += bu;
			s2 += (double)bn * bn / bu;
			k++;
			bn = bu = 0;
		}
		cmean = k ? (double)sn / k : 0;
		if (k < acc("disp_bins") || cmean < acc("disp_mean")) {
			res(r, nm, 2, "bins=%ld mean=%.2f", k, cmean);
			continue;
		}
		lam = (double)sn / su;
		x = s2 / lam - sn;
		q = gamq((k - 1) / 2.0, x / 2);
		p = gamp((k - 1) / 2.0, x / 2);
		p = 2 * (p < q ? p : q);
		p = p > 1 ? 1 : p;
		res(r, nm, p >= acc("disp_p"), "chi2=%.2f df=%ld index=%.4f p=%.4g min=%g", x, k - 1, x / (k - 1), p, acc("disp_p"));
	}
}

static void
tallan(struct run *r)
{
	long j, k, m, n, np;
	double *y, lam, a, e, p;
	int64_t u = r->per > 0 ? r->per : 1000000;
	char nm[32];

	if (r->nv < 40) {
		res(r, "allan", 2, "fewer than 40 records");
		return;
	}
	if (u < 1000000)
		u = 1000000;
	y = xalloc((r->live / u + 2) * sizeof *y);
	{
		int64_t bn = 0, bu = 0;
		uint32_t seg = r->v[0].seg;
		for (j = n = 0; j < r->nv; j++) {
			if (r->v[j].seg != seg) {
				bn = bu = 0;
				seg = r->v[j].seg;
			}
			bn += r->v[j].n;
			bu += r->v[j].us;
			if (bu >= u - u / 20) {
				y[n++] = bn * 1e6 / bu;
				bn = bu = 0;
			}
		}
	}
	lam = r->pulses * 1e6 / r->live;
	for (m = 1; n / (2 * m) >= acc("allan_pairs"); m *= 4) {
		double tau = m * u / 1e6, s1, s2, ov = 0;
		long no = 0;
		snprintf(nm, sizeof nm, "allan_%g", tau);
		if (lam * tau < acc("disp_mean")) {
			res(r, nm, 2, "mean=%.2f", lam * tau);
			continue;
		}
		np = n / (2 * m);
		for (j = 0, a = 0; j < np; j++) {
			for (k = 0, s1 = s2 = 0; k < m; k++) {
				s1 += y[2 * m * j + k];
				s2 += y[2 * m * j + m + k];
			}
			a += (s2 - s1) * (s2 - s1) / ((double)m * m);
		}
		for (k = 0, s1 = s2 = 0; k < m; k++) {
			s1 += y[k];
			s2 += y[m + k];
		}
		for (j = 0; j + 2 * m <= n; j++) {
			ov += (s2 - s1) * (s2 - s1) / ((double)m * m);
			no++;
			if (j + 2 * m < n) {
				s1 += y[j + m] - y[j];
				s2 += y[j + 2 * m] - y[j + m];
			}
		}
		e = lam / tau;
		p = gamq(np / 2.0, a / (2 * e) / 2);
		res(r, nm, p >= acc("allan_p"), "adev_cpm=%.4f poisson_cpm=%.4f ratio=%.4f pairs=%ld p=%.4g min=%g", 60 * sqrt(ov / no / 2), 60 * sqrt(e), sqrt(a / np / 2 / e), np, p, acc("allan_p"));
	}
	free(y);
}

static void
tinter(struct run *r)
{
	long n = r->ni, i, m, ge;
	double mn = INFINITY, *x, d, dd, s = 0, s2 = 0, c = 0, z, p, mean;
	struct rng g;
	int b, B = 1999;

	if (n < acc("ia_min")) {
		res(r, "interarrival", 2, "%ld intervals; needs pulse timestamps", n);
		res(r, "serial", 2, "%ld intervals", n);
		res(r, "deadtime", 2, "%ld intervals", n);
		return;
	}
	for (i = 0; i < n; i++) {
		if (r->ia[i] < mn)
			mn = r->ia[i];
		s += r->ia[i];
	}
	mean = s / n;
	x = xalloc(n * sizeof *x);
	for (i = m = 0; i < n; i++)
		if (r->ia[i] > mn || m < i)
			x[m++] = r->ia[i] - mn;
	d = ksexp(x, m);
	rseed(&g, 20240607);
	{
		int q = n > 2000 ? 2000 : (int)n;
		double *w = xalloc(q * sizeof *w);
		for (b = 0, ge = 0; b < B; b++) {
			for (i = 0; i < q; i++)
				w[i] = rexp(&g);
			dd = ksexp(w, q);
			ge += dd >= d;
		}
		free(w);
	}
	p = (ge + 1.0) / (B + 1);
	res(r, "interarrival", p >= acc("ia_p"), "n=%ld mean_us=%.1f sqrt(n)D=%.4f p=%.4g min=%g replicates=%d", n, mean, d, p, acc("ia_p"), B);
	for (i = 0, s2 = 0; i < n; i++)
		s2 += (r->ia[i] - mean) * (r->ia[i] - mean);
	for (i = 1; i < n; i++)
		c += (r->ia[i] - mean) * (r->ia[i - 1] - mean);
	c /= s2;
	z = (c + 1.0 / n) * sqrt(n);
	p = 2 * normsf(fabs(z));
	res(r, "serial", p >= acc("sc_p"), "r1=%.5f z=%.3f p=%.4g min=%g", c, z, p, acc("sc_p"));
	z = mn - (mean - mn) / n;
	if (r->dead > 0)
		res(r, "deadtime", r->minat + acc("dead_slack") >= r->dead * 1e6, "shortest_us=%.0f estimate_us=%.1f device_bound_us=%.1f shortest_before_that_reading_us=%.0f", mn, z > 0 ? z : 0, r->dead * 1e6, r->minat);
	else
		res(r, "deadtime", 2, "shortest_us=%.0f estimate_us=%.1f; the device gave no bound", mn, z > 0 ? z : 0);
	free(x);
}

static void
tpoll(struct run *r)
{
	double rel, f, med;

	if (!r->polls) {
		res(r, "jitter", 2, "no poll records");
		res(r, "loss", 2, "no poll records");
	} else {
		qsort(r->p99s, r->np, sizeof *r->p99s, dcmp);
		med = r->np ? r->p99s[r->np / 2] : 0;
		rel = med / r->per;
		res(r, "jitter", rel <= acc("jit_rel"), "p99_us=%.0f worst_p99_us=%.0f max_us=%.0f period_us=%lld rel=%.5f max=%g", med, r->p99, r->pmax, (long long)r->per, rel, acc("jit_rel"));
		f = (double)r->missed / (r->polls + r->missed);
		res(r, "loss", f <= acc("loss_frac"), "polls=%ld missed=%ld timeouts=%ld fraction=%.5f max=%g", r->polls, r->missed, r->tmo, f, acc("loss_frac"));
	}
	res(r, "duplicates", r->dup <= acc("dup_max"), "%ld", r->dup);
	res(r, "order", r->unord <= acc("order_max"), "%ld records out of order", r->unord);
	res(r, "damage", r->bad <= acc("bad_max"), "%ld malformed", r->bad);
}

static void
tdlog(struct run *r)
{
	long i, a, b, bad = 0, n = 0;
	int64_t tol = llround(acc("dlog_tol") * 1000), lo, hi, t0, t1;
	double worst = 0;

	if (!r->nd || r->nc < 2) {
		res(r, "datalog", 2, "needs count and dlog records of the same device");
		return;
	}
	if (!r->noff) {
		res(r, "datalog", 2, "device clock never read");
		return;
	}
	for (i = 0; i < r->nd; i++) {
		t0 = (int64_t)r->d[i].t * 1000 - r->offmax - tol;
		t1 = (int64_t)r->d[i].t * 1000 - r->offmin + tol;
		if (t0 < r->c[0].t || t1 > r->c[r->nc - 1].t)
			continue;
		lo = 0;
		hi = r->nc - 1;
		while (lo < hi) {
			a = (lo + hi + 1) / 2;
			if (r->c[a].t <= t0)
				lo = a;
			else
				hi = a - 1;
		}
		b = lo;
		while (b < r->nc - 1 && r->c[b].t < t1)
			b++;
		n++;
		if ((uint32_t)(r->d[i].n - r->c[lo].n) > (uint32_t)(r->c[b].n - r->c[lo].n))
			bad++;
		if ((double)(uint32_t)(r->c[b].n - r->c[lo].n) > worst)
			worst = (uint32_t)(r->c[b].n - r->c[lo].n);
	}
	if (n < acc("dlog_min"))
		res(r, "datalog", 2, "only %ld entries overlap the host record", n);
	else
		res(r, "datalog", bad <= acc("dlog_bad"), "entries=%ld outside=%ld widest_bracket=%.0f counts offset_ms=%lld..%lld", n, bad, worst, (long long)r->offmin, (long long)r->offmax);
}

static void
summary(struct run *r)
{
	double el = (r->t1 - r->t0) / 1000.0;

	res(r, "run", 3, "mode=%s elapsed_s=%.0f live_s=%.0f pulses=%lld cpm=%.3f (%.3f..%.3f) gaps=%ld resets=%ld wraps=%ld pulse_records=%ld dropped=%ld",
		r->sim[0] ? r->sim : "-", el, r->live / 1e6, (long long)r->pulses,
		r->live ? r->pulses * 6e7 / r->live : 0, r->live ? plo(r->pulses, 0.95) * 6e7 / r->live : 0, r->live ? phi(r->pulses, 0.95) * 6e7 / r->live : 0,
		r->gaps, r->resets, r->wraps, r->ni, r->pdrop);
}

static void
runinit(struct run *r, const char *src)
{
	memset(r, 0, sizeof *r);
	r->t0 = r->lastt = NOTIME;
	r->lastk = -1;
	r->per = 1000000;
	if (src)
		scpy(r->src, src, sizeof r->src);
}

static void
runfree(struct run *r)
{
	free(r->v);
	free(r->ia);
	free(r->c);
	free(r->d);
}

static void
load(struct run *r, char **args, int n)
{
	static struct lr l;
	static struct rec q;
	char **v, *s;
	int c, i, fd, k;
	size_t len;

	c = arclist(&v, args, n);
	for (i = 0; i < c; i++) {
		fd = strcmp(v[i], "-") ? open(v[i], O_RDONLY | O_CLOEXEC) : 0;
		if (fd < 0)
			die(EFAIL, "%s: %s", v[i], strerror(errno));
		lrinit(&l, fd, 0);
		while ((k = lrget(&l, &s, &len)) != 0) {
			if (k < 0 || rparse(&q, s, len)) {
				r->bad++;
				continue;
			}
			feed(r, &q);
		}
		if (fd > 0)
			close(fd);
		free(v[i]);
	}
	free(v);
}

static void
tests(struct run *r)
{
	tdisp(r);
	tallan(r);
	tinter(r);
	tpoll(r);
	tdlog(r);
}

static const char hchar[] =
	"usage: radscope char [-n source] [file | dir ...]\n"
	"characterise an instrument from its records: index of dispersion, Allan deviation,\n"
	"interarrival times, serial correlation, dead time, poll jitter and loss, agreement\n"
	"with the device's own log. One line per test: PASS, FAIL or SKIP, the source, the\n"
	"test, the numbers. Thresholds are those of doc/accept.md. Exit status 3 on FAIL.\n"
	"  -T  print the thresholds\n";

int
cchar(int argc, char **argv)
{
	static struct run r;
	int c, i;
	const char *src = 0;
	char *in[] = {"-"};

	if (cmdhelp(argc, argv, hchar))
		return EOK;
	while ((c = getopt(argc, argv, "n:Th")) != -1)
		switch (c) {
		case 'n': src = optarg; break;
		case 'T':
			for (i = 0; accept[i].id; i++)
				printf("%s\t%g\t%s\n", accept[i].id, accept[i].v, accept[i].unit);
			return fin();
		default: usage(hchar);
		}
	runinit(&r, src);
	if (optind < argc)
		load(&r, argv + optind, argc - optind);
	else
		load(&r, in, 1);
	summary(&r);
	tests(&r);
	printf("%s\t%s\ttotal\tpass=%d fail=%d skip=%d\n", r.nfail ? "FAIL" : r.npass ? "PASS" : "SKIP", r.src[0] ? r.src : "-", r.npass, r.nfail, r.nskip);
	i = r.nfail ? ETEST : r.npass ? EOK : EFAIL;
	runfree(&r);
	return fin() ? EFAIL : i;
}

static const char hverify[] =
	"usage: radscope verify [-k kind] [-n source] <run> [<run> ...]\n"
	"judge recorded runs against doc/accept.md; a run is an archive directory or file\n"
	"  -k any         the tests of `char' on every run (default)\n"
	"  -k background  also: a day of live time, few interruptions\n"
	"  -k datalog     the comparison with the device log must not be skipped\n"
	"  -k elevated    <background run> <run>: the second rate is higher (potassium\n"
	"                 chloride against background, altitude)\n"
	"  -k same        runs at one place on several days: homogeneous rates\n"
	"doc/protocol.md describes the experiments. Simulated runs are labelled and can\n"
	"never be evidence about hardware. Exit status 3 on FAIL.\n";

int
cverify(int argc, char **argv)
{
	struct run *r;
	int c, i, n, f = 0;
	const char *src = 0, *k = "any";
	double p, x, N = 0, T = 0, el;

	if (cmdhelp(argc, argv, hverify))
		return EOK;
	while ((c = getopt(argc, argv, "n:k:h")) != -1)
		switch (c) {
		case 'n': src = optarg; break;
		case 'k': k = optarg; break;
		default: usage(hverify);
		}
	n = argc - optind;
	if (n < 1 || n > 64)
		usage(hverify);
	if (strcmp(k, "any") && strcmp(k, "background") && strcmp(k, "datalog") && strcmp(k, "elevated") && strcmp(k, "same"))
		usage(hverify);
	if ((!strcmp(k, "elevated") && n != 2) || (!strcmp(k, "same") && n < 2))
		usage(hverify);
	r = xalloc(n * sizeof *r);
	for (i = 0; i < n; i++) {
		printf("INFO\t-\trunfile\t%s\n", argv[optind + i]);
		runinit(&r[i], src);
		load(&r[i], argv + optind + i, 1);
		summary(&r[i]);
		if (!strcmp(r[i].sim, "sim"))
			res(&r[i], "evidence", 3, "simulated data, no statement about hardware");
		if (!r[i].nv && !r[i].ni)
			res(&r[i], "data", 0, "no measurements");
		tests(&r[i]);
		if (!strcmp(k, "background")) {
			el = (r[i].t1 - r[i].t0) / 1000.0;
			res(&r[i], "duration", r[i].live / 1e6 >= acc("day_s"), "live_s=%.0f min=%g", r[i].live / 1e6, acc("day_s"));
			res(&r[i], "livefrac", el > 0 && r[i].live / 1e6 / el >= acc("live_frac"), "fraction=%.5f min=%g", el > 0 ? r[i].live / 1e6 / el : 0, acc("live_frac"));
		}
		if (!strcmp(k, "datalog") && (!r[i].nd || r[i].nc < 2))
			res(&r[i], "datalog_present", 0, "no overlapping data log");
	}
	if (!strcmp(k, "elevated")) {
		p = pratio(r[1].pulses, r[1].live, r[0].pulses, r[0].live);
		res(&r[1], "elevated", p < acc("elev_p"), "n=%lld us=%lld background n=%lld us=%lld ratio=%.4f p=%.4g max=%g", (long long)r[1].pulses, (long long)r[1].live, (long long)r[0].pulses, (long long)r[0].live, (double)r[1].pulses / r[1].live / ((double)r[0].pulses / r[0].live), p, acc("elev_p"));
	}
	if (!strcmp(k, "same")) {
		for (i = 0; i < n; i++) {
			N += r[i].pulses;
			T += r[i].live;
		}
		for (i = 0, x = 0; i < n; i++)
			if (T > 0 && r[i].live > 0)
				x += pow(r[i].pulses - N * r[i].live / T, 2) / (N * r[i].live / T);
		p = gamq((n - 1) / 2.0, x / 2);
		res(&r[0], "same", p >= acc("same_p"), "runs=%d chi2=%.3f p=%.4g min=%g", n, x, p, acc("same_p"));
	}
	for (i = 0; i < n; i++) {
		f += r[i].nfail;
		runfree(&r[i]);
	}
	free(r);
	printf("%s\t-\tverdict\t%d failed\n", f ? "FAIL" : "PASS", f);
	return fin() ? EFAIL : f ? ETEST : EOK;
}
