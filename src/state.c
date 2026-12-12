/*
 * Copyright (C) 2026 Ivan Gaydardzhiev
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "rs.h"
#include <sys/wait.h>

#define NS 32
#define NC 64
#define NQ 64

struct seen {
	char name[32];
	int64_t t, gaps;
	int lost, live;
};

static struct seen *
seenof(struct seen *s, int *n, const char *name)
{
	int i;

	for (i = 0; i < *n && strcmp(s[i].name, name); i++)
		;
	if (i == NS)
		return 0;
	if (i == *n) {
		memset(&s[i], 0, sizeof s[i]);
		scpy(s[i].name, name, sizeof s[i].name);
		s[i].t = NOTIME;
		(*n)++;
	}
	return &s[i];
}

static int
israw(const char *k)
{
	static const char *const r[] = {"count", "dpc", "pulse", "fix", "raw", 0};
	int i;

	for (i = 0; r[i]; i++)
		if (!strcmp(r[i], k))
			return 1;
	return 0;
}

static void
wstate(const char *dir, const char *name, const char *text)
{
	char a[1200], b[1200];
	int fd;

	snprintf(a, sizeof a, "%.1000s/.%s.%ld", dir, name, (long)getpid());
	snprintf(b, sizeof b, "%.1000s/%s", dir, name);
	fd = open(a, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd < 0) {
		warn("%s: %s", a, strerror(errno));
		return;
	}
	if (wrall(fd, text, strlen(text)) || close(fd) || rename(a, b)) {
		warn("%s: %s", b, strerror(errno));
		unlink(a);
	}
}

static const char hstate[] =
	"usage: radscope state [-i secs] [-g secs] [-q] <dir>\n"
	"keep the files rate, baseline, verdict, health, alert and position in <dir> current\n"
	"from a stream with stat, base, alert, fix and raw records, and copy the stream\n"
	"  -i secs  write health at least this often, default 10\n"
	"  -g secs  a source silent for longer is `silent' in health, default 30\n"
	"  -q       no output\n"
	"every file is replaced by rename, so a reader never sees half of one; each line is\n"
	"a name, a tab and a value. The contents are described in doc/station.md\n";

int
cstate(int argc, char **argv)
{
	static struct lr l;
	static struct rec r;
	static struct seen s[NS];
	const char *dir;
	char b[LMAX * 2], a[32], alerts[10][LMAX / 4], *q;
	size_t n;
	double iv = 10, sil = 30, volts = NAN;
	int c, quiet = 0, ns = 0, na = 0, i, k, end = 0;
	int64_t last = 0, recs = 0, arr = 0, lastt = NOTIME, now, batt = NOTIME;
	struct pollfd p;

	if (cmdhelp(argc, argv, hstate))
		return EOK;
	while ((c = getopt(argc, argv, "i:g:qh")) != -1)
		switch (c) {
		case 'i': iv = num(optarg); break;
		case 'g': sil = num(optarg); break;
		case 'q': quiet = 1; break;
		default: usage(hstate);
		}
	if (optind != argc - 1 || !(iv > 0) || !(sil > 0))
		usage(hstate);
	dir = argv[optind];
	if (mkdir(dir, 0755) && errno != EEXIST)
		die(EFAIL, "%s: %s", dir, strerror(errno));
	sigs();
	nonblock(0);
	lrinit(&l, 0, 1);
	arr = mono_us();
	for (;;) {
		k = quit ? 0 : lrget(&l, &q, &n);
		if (k == 1) {
			if (!quiet) {
				fwrite(q, 1, n, stdout);
				putchar('\n');
			}
			if (rparse(&r, q, n))
				continue;
			recs++;
			arr = mono_us();
			if (lastt == NOTIME || r.t > lastt)
				lastt = r.t;
			if (riskey(&r, "session") || israw(r.f[2]) || riskey(&r, "gap")) {
				struct seen *e = seenof(s, &ns, r.f[1]);
				if (e && riskey(&r, "gap"))
					e->gaps++;
				else if (e && (e->t == NOTIME || r.t > e->t))
					e->t = r.t;
				if (e && riskey(&r, "session") && r.nf > 4)
					e->live = !strcmp(r.f[4], "live");
			}
			tfmt(a, r.t);
			if (riskey(&r, "stat") && r.nf > 9) {
				snprintf(b, sizeof b, "time\t%s\ncpm\t%s\nlo\t%s\nhi\t%s\nconf\t%s\npulses\t%s\nus\t%s\n", a, r.f[5], r.f[6], r.f[7], r.f[8], r.f[3], r.f[4]);
				wstate(dir, "rate", b);
				snprintf(b, sizeof b, "time\t%s\nverdict\t%s\n", a, r.f[9]);
				wstate(dir, "verdict", b);
			} else if (riskey(&r, "base") && r.nf > 8) {
				snprintf(b, sizeof b, "time\t%s\ncpm\t%s\nlo\t%s\nhi\t%s\npulses\t%s\nus\t%s\nstate\t%s\n", a, r.f[5], r.f[6], r.f[7], r.f[3], r.f[4], r.f[8]);
				wstate(dir, "baseline", b);
			} else if (riskey(&r, "fix") && r.nf > 9) {
				snprintf(b, sizeof b, "time\t%s\nlat\t%s\nlon\t%s\nalt\t%s\nsats\t%s\nhdop\t%s\nclock\t%s\n", a, r.f[3], r.f[4], r.f[5], r.f[6], r.f[7], r.f[9]);
				wstate(dir, "position", b);
			} else if (riskey(&r, "alert") && r.nf > 5) {
				memmove(alerts[1], alerts[0], sizeof alerts - sizeof alerts[0]);
				snprintf(alerts[0], sizeof alerts[0], "%s\t%s\t%s\t%.800s\n", a, r.f[3], r.f[4], r.f[5]);
				na += na < 10;
				for (b[0] = 0, i = 0; i < na; i++)
					strcat(b, alerts[i]);
				wstate(dir, "alert", b);
			} else if (riskey(&r, "bat")) {
				volts = rval(&r, "volts");
				batt = r.t;
			}
		} else if (k == 0)
			end = 1;
		if (end || mono_us() - last >= iv * 1e6) {
			char v[32];
			int m, live = 0, silent = 0;
			last = mono_us();
			for (i = 0; i < ns; i++)
				live |= s[i].live;
			now = lastt == NOTIME ? NOTIME : live ? now_ms() : lastt;
			for (i = 0; i < ns; i++)
				silent += s[i].t == NOTIME || now - s[i].t > sil * 1000;
			m = snprintf(b, sizeof b, "written\t%s\n", tfmt(a, now_ms()));
			m += snprintf(b + m, sizeof b - m, "state\t%s\n", end ? "ended" : !ns ? "nodata" : silent ? "silent" : "ok");
			m += snprintf(b + m, sizeof b - m, "records\t%lld\nlast\t%s\n", (long long)recs, lastt == NOTIME ? "-" : tfmt(a, lastt));
			if (!isnan(volts)) {
				snprintf(v, sizeof v, "%.3f", volts);
				m += snprintf(b + m, sizeof b - m, "battery\t%s\t%s\n", v, tfmt(a, batt));
			}
			for (i = 0; i < ns && m < (int)sizeof b - 200; i++)
				m += snprintf(b + m, sizeof b - m, "source\t%s\t%s\t%s\tgaps %lld\n", s[i].name, s[i].t == NOTIME || now - s[i].t > sil * 1000 ? "silent" : "ok", s[i].t == NOTIME ? "-" : tfmt(a, s[i].t), (long long)s[i].gaps);
			wstate(dir, "health", b);
		}
		if (end)
			break;
		if (k == -1) {
			if (fflush(stdout))
				return EFAIL;
			p.fd = 0;
			p.events = POLLIN;
			k = (int)((iv * 1e6 - (mono_us() - last)) / 1000) + 1;
			poll(&p, 1, k < 1 ? 1 : k);
		}
	}
	(void)arr;
	return fin();
}

struct job {
	char kind[32], sev[16], text[400], time[32];
	int tries;
	int64_t due;
};

struct cfg {
	char src[32], name[40], val[64];
};

struct lim {
	char name[40];
	double lo, hi;
	int out;
};

struct mute {
	char key[80];
	int64_t t;
	int n;
};

static struct {
	char **hook;
	struct job q[NQ];
	int nq, force, live, hb;
	pid_t pid;
	int64_t started, quietms;
	double timeout;
	struct mute m[NC];
	int nm;
	long alerts, lost;
} al;

static void
hookrun(void)
{
	int st, k;
	int64_t now = mono_us();
	struct job *j = &al.q[0];

	if (al.pid > 0) {
		k = waitpid(al.pid, &st, WNOHANG);
		if (k == 0) {
			if (now - al.started > al.timeout * 1e6)
				kill(-al.pid, SIGKILL);
			return;
		}
		al.pid = 0;
		if (WIFEXITED(st) && WEXITSTATUS(st) == 0) {
			memmove(al.q, al.q + 1, --al.nq * sizeof *al.q);
		} else if (++j->tries >= 3) {
			put(now_ms(), "alert", "diag", "hook\tgiven up after 3 attempts: %s", j->kind);
			warn("hook failed 3 times: %s %s", j->kind, j->text);
			memmove(al.q, al.q + 1, --al.nq * sizeof *al.q);
		} else {
			warn("hook failed (%d), attempt %d", WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st), j->tries);
			j->due = now + 5000000LL * j->tries;
		}
	}
	if (!al.nq || now < al.q[0].due)
		return;
	fflush(stdout);
	al.pid = fork();
	if (al.pid == 0) {
		char *v[40];
		int n, i;
		setpgid(0, 0);
		for (n = 0; al.hook[n] && n < 32; n++)
			v[n] = al.hook[n];
		v[n++] = j->kind;
		v[n++] = j->sev;
		v[n++] = j->time;
		v[n++] = j->text;
		v[n] = 0;
		i = open("/dev/null", O_RDWR);
		dup2(i, 0);
		dup2(2, 1);
		signal(SIGINT, SIG_DFL);
		signal(SIGTERM, SIG_DFL);
		signal(SIGHUP, SIG_DFL);
		execvp(v[0], v);
		_exit(127);
	}
	if (al.pid < 0) {
		al.pid = 0;
		j->due = now + 5000000;
		return;
	}
	setpgid(al.pid, al.pid);
	al.started = now;
}

static void
dispatch(int64_t t, const char *kind, const char *sev, const char *text, const char *src)
{
	char k[80];
	struct job *j;
	int i, more = 0;

	if (!al.hook || !(al.live || al.force))
		return;
	snprintf(k, sizeof k, "%.40s %.35s", kind, src);
	for (i = 0; i < al.nm && strcmp(al.m[i].key, k); i++)
		;
	if (strcmp(kind, "heartbeat")) {
		if (i < al.nm && t - al.m[i].t < al.quietms) {
			al.m[i].n++;
			return;
		}
		if (i == al.nm) {
			if (al.nm == NC) {
				memmove(al.m, al.m + 1, (NC - 1) * sizeof *al.m);
				i = --al.nm;
			}
			scpy(al.m[i].key, k, sizeof al.m[i].key);
			al.m[i].n = 0;
			al.nm++;
		}
		more = al.m[i].n;
		al.m[i].n = 0;
		al.m[i].t = t;
	}
	if (al.nq == NQ) {
		al.lost++;
		warn("too many alerts waiting for the hook; %ld lost", al.lost);
		return;
	}
	j = &al.q[al.nq++];
	memset(j, 0, sizeof *j);
	scpy(j->kind, kind, sizeof j->kind);
	scpy(j->sev, sev, sizeof j->sev);
	tfmt(j->time, t);
	if (more)
		snprintf(j->text, sizeof j->text, "%.300s (and %d more of this kind)", text, more);
	else
		scpy(j->text, text, sizeof j->text);
}

static void __attribute__((format(printf, 5, 6)))
raise_(int64_t t, const char *kind, const char *sev, const char *src, const char *fmt, ...)
{
	char b[300];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(b, sizeof b, fmt, ap);
	va_end(ap);
	put(t, "alert", "alert", "%s\t%s\t%s\t%s", kind, sev, b, src);
	al.alerts++;
	dispatch(t, kind, sev, b, src);
}

static const char halert[] =
	"usage: radscope alert [options] [-- command [argument ...]]\n"
	"write alert records for: gaps, silent sources and their return, sequential detectors,\n"
	"low battery, changed or out-of-range detector parameters, a tube without pulses, an\n"
	"archive that could not be written; and run the command for each of them and for alert records in the input,\n"
	"with the arguments kind, severity, UNIX time and text added\n"
	"  -g secs         a source silent for longer is lost, default 30\n"
	"  -b volts        battery low, default 3.5\n"
	"  -p name=lo:hi   range of a cfg value, e.g. tubeDeadTime=0:0.0005 (repeatable)\n"
	"  -H secs         heartbeat records, default 3600, 0 none; -B  also to the command\n"
	"  -q secs         do not repeat an alert of one kind and source within this time\n"
	"                  to the command, default 600; the records are always written\n"
	"  -t secs         time limit of the command, default 60; three attempts are made\n"
	"  -f              run the command for replayed and simulated streams too\n"
	"  -A              copy the input records too\n"
	"the command never delays the stream\n";

int
calert(int argc, char **argv)
{
	static struct lr l;
	static struct rec r;
	static struct seen s[NS];
	static struct cfg cf[NC];
	static struct base bs;
	struct lim lim[16];
	double sil = 30, low = 3.5, hb = 3600, zero = 0, rate;
	int c, k, i, all = 0, ns = 0, ncf = 0, nl = 0, isl = 0;
	int64_t now = NOTIME, arr = mono_us(), first = NOTIME, nexthb = NOTIME, recs = 0, gaps = 0;
	char *q, *e, dsrc[32] = "";
	size_t n;
	struct pollfd p;

	if (cmdhelp(argc, argv, halert))
		return EOK;
	al.quietms = 600000;
	al.timeout = 60;
	while ((c = getopt(argc, argv, "+g:b:p:H:Bq:t:fAh")) != -1)
		switch (c) {
		case 'g': sil = num(optarg); break;
		case 'b': low = num(optarg); break;
		case 'p':
			e = strchr(optarg, '=');
			if (!e || nl == LEN(lim) || sscanf(e + 1, "%lf:%lf", &lim[nl].lo, &lim[nl].hi) != 2 || !(lim[nl].lo <= lim[nl].hi))
				usage(halert);
			*e = 0;
			scpy(lim[nl].name, optarg, sizeof lim[nl].name);
			lim[nl++].out = 0;
			break;
		case 'H': hb = num(optarg); break;
		case 'B': al.hb = 1; break;
		case 'q': al.quietms = llround(num(optarg) * 1000); break;
		case 't': al.timeout = num(optarg); break;
		case 'f': al.force = 1; break;
		case 'A': all = 1; break;
		default: usage(halert);
		}
	if (!(sil > 0) || (hb != 0 && !(hb >= 1)) || al.quietms < 0 || !(al.timeout > 0))
		usage(halert);
	al.hook = optind < argc ? argv + optind : 0;
	baseinit(&bs, 60, 3600, 86400, 0.001);
	sigs();
	nonblock(0);
	lrinit(&l, 0, 1);
	for (;;) {
		k = quit ? 0 : lrget(&l, &q, &n);
		if (k == 1 && !rparse(&r, q, n)) {
			struct seen *u;
			recs++;
			arr = mono_us();
			if (now == NOTIME || r.t > now)
				now = r.t;
			if (first == NOTIME) {
				first = r.t;
				nexthb = hb > 0 ? r.t + llround(hb * 1000) : INT64_MAX;
			}
			u = riskey(&r, "session") || israw(r.f[2]) ? seenof(s, &ns, r.f[1]) : 0;
			if (u && riskey(&r, "session") && r.nf > 4) {
				u->live = !strcmp(r.f[4], "live");
				for (al.live = isl = 0, i = 0; i < ns; i++) {
					al.live |= s[i].live;
					isl |= s[i].live;
				}
			}
			for (i = 0; i < ns; i++)
				if (!s[i].lost && s[i].t != NOTIME && now - s[i].t > sil * 1000) {
					s[i].lost = 1;
					raise_(s[i].t + llround(sil * 1000), "lost", "alarm", s[i].name, "no data from %s for %g s", s[i].name, sil);
				}
			if (all)
				rput(stdout, &r);
			if (u && israw(r.f[2])) {
				if (u->lost)
					raise_(r.t, "back", "info", u->name, "data from %s again after %.0f s", u->name, (r.t - u->t) / 1000.0);
				u->lost = 0;
				u->t = r.t;
			}
			if (riskey(&r, "gap") && r.nf > 5) {
				gaps++;
				raise_(r.t, "gap", "warn", r.f[1], "%.0f s without data from %s: %s", rval(&r, "t1") - rval(&r, "t0"), r.f[1], r.f[5]);
			} else if (riskey(&r, "det") && r.nf > 8 && !strcmp(r.f[8], "alarm"))
				raise_(r.t, "detect", "alarm", r.f[3], "%s detects an increase over %.1f CPM", r.f[3], rval(&r, "r0") * 60);
			else if (riskey(&r, "bat") && rval(&r, "volts") > 0) {
				double v = rval(&r, "volts");
				static int was;
				if (v < low && !was)
					raise_(r.t, "battery", "warn", r.f[1], "battery of %s at %.2f V", r.f[1], v);
				was = v < low || (was && v < low + 0.1);
			} else if (riskey(&r, "cfg") && r.nf > 4) {
				double v = fnum(r.f[4]);
				for (i = 0; i < nl; i++)
					if (!strcmp(lim[i].name, r.f[3])) {
						int o = !(v >= lim[i].lo && v <= lim[i].hi);
						if (o && !lim[i].out)
							raise_(r.t, "range", "warn", r.f[1], "%s is %s, expected %g to %g", r.f[3], r.f[4], lim[i].lo, lim[i].hi);
						lim[i].out = o;
					}
				for (i = 0; i < ncf && (strcmp(cf[i].src, r.f[1]) || strcmp(cf[i].name, r.f[3])); i++)
					;
				if (i < NC) {
					if (i == ncf) {
						ncf++;
						scpy(cf[i].src, r.f[1], sizeof cf[i].src);
						scpy(cf[i].name, r.f[3], sizeof cf[i].name);
					} else if (strncmp(cf[i].val, r.f[4], sizeof cf[i].val - 1) && strcmp(r.f[3], "tubeDeadTime") && strcmp(r.f[3], "gpsOffset"))
						raise_(r.t, "config", "warn", r.f[1], "%s changed from %s to %s", r.f[3], cf[i].val, r.f[4]);
					scpy(cf[i].val, r.f[4], sizeof cf[i].val);
				}
			} else if (riskey(&r, "disk") && r.nf > 3)
				raise_(r.t, "disk", "alarm", r.f[1], "the archive could not be written; %s", r.f[3]);
			else if (riskey(&r, "alert") && r.nf > 5) {
				al.alerts++;
				dispatch(r.t, r.f[3], r.f[4], r.f[5], r.f[1]);
			} else if (riskey(&r, "dpc") && rint64(&r, "us") > 0) {
				int64_t m = rint64(&r, "n"), us = rint64(&r, "us");
				if (!dsrc[0])
					scpy(dsrc, r.f[1], sizeof dsrc);
				if (!strcmp(dsrc, r.f[1]) && m >= 0) {
					zero = m ? 0 : zero + us / 1e6;
					rate = bs.st == BLEARN ? 0 : baserate(&bs);
					if (rate > 0 && exp(-rate * zero) < 1e-9) {
						raise_(r.t, "nopulse", "alarm", dsrc, "no pulse for %.0f s at a background of %.1f CPM", zero, rate * 60);
						zero = 0;
					}
					basefeed(&bs, m, us);
				}
			}
		}
		if (k == 0)
			break;
		if (now != NOTIME) {
			int64_t t = now + (isl ? (mono_us() - arr) / 1000 : 0);
			if (isl && k == -1)
				for (i = 0; i < ns; i++)
					if (!s[i].lost && s[i].t != NOTIME && t - s[i].t > sil * 1000) {
						s[i].lost = 1;
						raise_(t, "lost", "alarm", s[i].name, "no data from %s for %g s", s[i].name, sil);
					}
			if (t >= nexthb) {
				put(nexthb, "alert", "hb", "%lld\t%lld\t%lld\t%ld", (long long)(nexthb - first) / 1000, (long long)recs, (long long)gaps, al.alerts);
				if (al.hb) {
					char b[200];
					snprintf(b, sizeof b, "up %lld s, %lld records, %lld gaps, %ld alerts", (long long)(nexthb - first) / 1000, (long long)recs, (long long)gaps, al.alerts);
					dispatch(nexthb, "heartbeat", "info", b, "alert");
				}
				nexthb += ((t - nexthb) / llround(hb * 1000) + 1) * llround(hb * 1000);
			}
		}
		if (al.hook)
			hookrun();
		if (k == -1) {
			if (fflush(stdout))
				return EFAIL;
			p.fd = 0;
			p.events = POLLIN;
			poll(&p, 1, al.nq || al.pid > 0 ? 50 : 500);
		}
	}
	if (now != NOTIME && isl && !quit)
		raise_(now_ms(), "end", "alarm", "alert", "the stream has ended");
	arr = mono_us();
	while ((al.nq || al.pid > 0) && mono_us() - arr < (al.timeout * 3 + 20) * 1e6) {
		hookrun();
		msleep(20);
	}
	return fin();
}
