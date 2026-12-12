/*
 * Copyright (C) 2026 Ivan Gaydardzhiev
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "rs.h"
#include <termios.h>

#define RING 512
#define DLMAX 100000

enum { FFRAG, FDELAY, FSTALE, FCORR, FDROP, FLATE, FGONE, FRESET, FSET, FCLOCK, FTRUNC, FDOUBLE, FNUL };
static const char *fname[] = {"frag", "delay", "stale", "corrupt", "drop", "late", "gone", "reset", "set", "clock", "trunc", "double", "nul"};

struct fault {
	int kind;
	long at;
	int every;
	long arg;
};

struct dle {
	uint32_t t, n;
	char start;
};

struct dev {
	struct rng r;
	double cps, tau;
	int64_t t0, next, lastp, done;
	uint32_t cnt;
	uint32_t ring[RING];
	uint32_t lost[RING];
	unsigned wr, rd, pend, drops, handed;
	int64_t clk;
	struct dle *dl;
	int ndl, logs;
	int64_t nextlog;
	int pulse;
	const char *hw;
	const char *unsup[16];
	int nun;
	uint32_t rate[60];
	int64_t sec;
	int mindt;
};

static struct fault fl[64];
static int nfl;
static int mfd = -1, sfd = -1;
static const char *lnk;

static void
pty(void)
{
	struct termios t;
	const char *s;

	mfd = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
	if (mfd < 0 || grantpt(mfd) || unlockpt(mfd) || !(s = ptsname(mfd)))
		die(EFAIL, "pty: %s", strerror(errno));
	sfd = open(s, O_RDWR | O_NOCTTY | O_CLOEXEC);
	if (sfd < 0 || tcgetattr(sfd, &t))
		die(EFAIL, "%s: %s", s, strerror(errno));
	t.c_iflag = t.c_oflag = t.c_lflag = 0;
	t.c_cflag |= CS8 | CREAD | CLOCAL;
	tcsetattr(sfd, TCSANOW, &t);
	nonblock(mfd);
	if (lnk) {
		char b[512];
		snprintf(b, sizeof b, "%s.new", lnk);
		unlink(b);
		if (symlink(s, b) || rename(b, lnk))
			die(EFAIL, "%s: %s", lnk, strerror(errno));
	} else {
		printf("%s\n", s);
		fflush(stdout);
	}
}

static void
unpty(void)
{
	if (lnk)
		unlink(lnk);
	close(sfd);
	close(mfd);
	mfd = sfd = -1;
}

static uint32_t
devtime(const struct dev *d, int64_t now)
{
	return (uint32_t)(d->clk + (now - d->t0) / 1000000);
}

static void
dlput(struct dev *d, uint32_t t, uint32_t n, int start)
{
	if (d->ndl == DLMAX) {
		memmove(d->dl, d->dl + DLMAX / 2, DLMAX / 2 * sizeof *d->dl);
		d->ndl = DLMAX / 2;
	}
	d->dl[d->ndl].t = t;
	d->dl[d->ndl].n = n;
	d->dl[d->ndl++].start = start;
}

static void
advance(struct dev *d, int64_t now)
{
	int64_t iv, s;

	for (;;) {
		if (d->logs && d->nextlog <= now && d->nextlog <= d->next) {
			dlput(d, devtime(d, d->nextlog), d->cnt, 0);
			d->nextlog += d->logs * 1000000LL;
			continue;
		}
		if (d->next > now)
			break;
		iv = d->next - d->lastp;
		if (iv >= d->tau * 1e6) {
			d->lastp = d->next;
			d->cnt++;
			if (iv < d->mindt)
				d->mindt = iv;
			s = (d->next - d->t0) / 1000000;
			while (d->sec < s)
				d->rate[++d->sec % 60] = 0;
			d->rate[d->sec % 60]++;
			if (d->wr - d->rd < RING) {
				d->ring[d->wr % RING] = (uint32_t)(d->next - d->t0);
				d->lost[d->wr++ % RING] = d->pend;
				d->pend = 0;
			} else {
				d->pend++;
				d->drops++;
			}
		}
		d->next += (int64_t)(rexp(&d->r) / d->cps * 1e6) + 1;
	}
}

static int
word(const char **s, const char *w)
{
	size_t n = strlen(w);

	if (strncmp(*s, w, n) || ((*s)[n] && (*s)[n] != ' '))
		return 0;
	*s += n;
	while (**s == ' ')
		(*s)++;
	return 1;
}

static char *obuf;
static size_t on, ocap;

static void
out(const char *fmt, ...)
{
	va_list ap;
	int n;

	if (on + 256 > ocap) {
		ocap = ocap ? ocap * 2 : 4096;
		obuf = realloc(obuf, ocap);
		if (!obuf)
			die(EFAIL, "out of memory");
	}
	va_start(ap, fmt);
	n = vsnprintf(obuf + on, ocap - on, fmt, ap);
	va_end(ap);
	on += n;
}

static int
arg32(const char **s, uint32_t *v)
{
	char *e;
	unsigned long u;

	if (**s < '0' || **s > '9')
		return 0;
	u = strtoul(*s, &e, 10);
	if (u > 0xffffffffUL || (*e && *e != ' '))
		return 0;
	*v = u;
	while (*e == ' ')
		e++;
	*s = e;
	return 1;
}

static void
answer(struct dev *d, const char *q, int64_t now, int trunc)
{
	const char *s = q;
	uint32_t a = 0, b = 0xffffffffu, c = 0xffffffffu, k = 0, v;
	int i;
	unsigned n;

	on = 0;
	if (strlen(q) > 63)
		goto err;
	if (word(&s, "GET")) {
		for (i = 0; i < d->nun; i++)
			if (!strncmp(s, d->unsup[i], strlen(d->unsup[i])))
				goto err;
		if (word(&s, "datalog")) {
			if (arg32(&s, &a) && arg32(&s, &b))
				arg32(&s, &c);
			if (*s)
				goto err;
			out("OK time,tubePulseCount");
			for (i = 0; i < d->ndl && k < c; i++) {
				if (d->dl[i].t < a || d->dl[i].t > b)
					continue;
				if (trunc && i > d->ndl / 2) {
					out(";ERROR");
					break;
				}
				out("%s;%lu,%lu", d->dl[i].start ? ";" : "", (unsigned long)d->dl[i].t, (unsigned long)d->dl[i].n);
				k++;
			}
			out("\r\n");
			return;
		}
		if (word(&s, "deviceId") && !*s)
			out("OK %s;Rad Pro 3.2/en;%s\r\n", d->hw, "b5706d937087f975b5812810");
		else if (word(&s, "deviceBatteryVoltage") && !*s)
			out("OK 3.912\r\n");
		else if (word(&s, "deviceTime") && !*s)
			out("OK %lu\r\n", (unsigned long)devtime(d, now));
		else if (word(&s, "deviceTimeZone") && !*s)
			out("OK 1.0\r\n");
		else if (word(&s, "tubeType") && !*s)
			out("OK J321\r\n");
		else if (word(&s, "tubeTime") && !*s)
			out("OK %lu\r\n", (unsigned long)((now - d->t0) / 1000000 + 16000));
		else if (word(&s, "tubePulseCount") && !*s)
			out("OK %lu\r\n", (unsigned long)d->cnt);
		else if (word(&s, "tubeRate") && !*s) {
			n = d->sec < 60 ? d->sec + 1 : 60;
			for (i = k = 0; i < (int)n; i++)
				k += d->rate[i];
			out("OK %.3f\r\n", k * 60.0 / n);
		} else if (word(&s, "tubeSensitivity") && !*s)
			out("OK 153.800\r\n");
		else if (word(&s, "tubeDeadTime") && !*s)
			out("OK %.7f\r\n", (d->mindt > 65535 ? 65535 : d->mindt) / 1e6);
		else if (word(&s, "tubeDeadTimeCompensation") && !*s)
			out("OK 0.0000000\r\n");
		else if (d->pulse && word(&s, "pulseLog") && !*s) {
			unsigned m = d->wr - d->rd;
			if (m > 128)
				m = 128;
			v = d->handed;
			for (n = 0; n < m; n++)
				v += 1 + d->lost[(d->rd + n) % RING];
			out("OK 1000000,%lu,%lu,%lu", (unsigned long)(uint32_t)(now - d->t0), (unsigned long)v, (unsigned long)d->drops);
			for (n = 0; n < m; n++, d->rd++) {
				out(";%lu", (unsigned long)d->ring[d->rd % RING]);
				if (d->lost[d->rd % RING])
					out(",%lu", (unsigned long)d->lost[d->rd % RING]);
			}
			d->handed = v;
			out("\r\n");
		} else
			goto err;
		return;
	}
	if (word(&s, "SET") || word(&s, "RESET") || word(&s, "START")) {
		warn("the host sent a command which changes the device: %s", q);
		out("OK\r\n");
		return;
	}
err:
	on = 0;
	out("ERROR\r\n");
}

static const char hemu[] =
	"usage: radscope emu [options]\n"
	"emulate a Rad Pro device on a pseudo-terminal, for testing src gc03; prints the\n"
	"path of the terminal\n"
	"  -l path       make path a symbolic link to the terminal instead\n"
	"  -S seed       default 1\n"
	"  -b cpm        pulse rate, default 600\n"
	"  -t us         dead time, default 100\n"
	"  -c count      counter start value\n"
	"  -L secs       log interval of the device, default 1; 0 for off\n"
	"  -o secs       device clock offset from the host clock\n"
	"  -H n          precede the live log by n old sessions\n"
	"  -P            firmware with the pulseLog command\n"
	"  -i hardware   hardware id, default `FNIRSI GC-03 simulator'\n"
	"  -u property   answer ERROR for this property (repeatable)\n"
	"  -T secs       stop after this time\n"
	"  -f kind@n[:arg]   inject a fault at request n (repeatable); kind%n for every nth\n"
	"kinds: frag, delay:ms, late:ms (answer after the host gave up), stale (an extra old\n"
	"answer first), double, corrupt, nul, drop, gone:ms (unplugged), reset, set:count,\n"
	"clock:secs, trunc (data log interrupted)\n";

int
cemu(int argc, char **argv)
{
	static struct dev d;
	int c, i, k, n = 0, hist = 0;
	uint64_t seed = 1;
	double T = 0, off = 0, cpm = 600;
	char q[256], last[128] = "OK 7\r\n", *e;
	int64_t now, w, start;
	long req = 0;
	struct pollfd p;
	char ch;

	if (cmdhelp(argc, argv, hemu))
		return EOK;
	d.hw = "FNIRSI GC-03 simulator";
	d.tau = 100e-6;
	d.logs = 1;
	d.mindt = 65535;
	while ((c = getopt(argc, argv, "l:S:b:t:c:L:o:H:Pi:u:T:f:h")) != -1)
		switch (c) {
		case 'l': lnk = optarg; break;
		case 'S': seed = (uint64_t)inum(optarg); break;
		case 'b': cpm = num(optarg); break;
		case 't': d.tau = num(optarg) / 1e6; break;
		case 'c': d.cnt = (uint32_t)inum(optarg); break;
		case 'L': d.logs = (int)inum(optarg); break;
		case 'o': off = num(optarg); break;
		case 'H': hist = (int)inum(optarg); break;
		case 'P': d.pulse = 1; break;
		case 'i': d.hw = optarg; break;
		case 'u':
			if (d.nun < LEN(d.unsup))
				d.unsup[d.nun++] = optarg;
			break;
		case 'T': T = num(optarg); break;
		case 'f':
			if (nfl == LEN(fl))
				die(EUSE, "too many faults");
			for (i = 0; i < LEN(fname); i++) {
				k = strlen(fname[i]);
				if (!strncmp(optarg, fname[i], k) && (optarg[k] == '@' || optarg[k] == '%'))
					break;
			}
			if (i == LEN(fname))
				die(EUSE, "unknown fault %s", optarg);
			fl[nfl].kind = i;
			fl[nfl].every = optarg[k] == '%';
			fl[nfl].at = strtol(optarg + k + 1, &e, 10);
			if (fl[nfl].at < 1)
				die(EUSE, "bad fault %s", optarg);
			fl[nfl++].arg = *e == ':' ? strtol(e + 1, 0, 10) : 0;
			break;
		default: usage(hemu);
		}
	if (optind < argc || cpm <= 0)
		usage(hemu);
	sigs();
	signal(SIGPIPE, SIG_IGN);
	rseed(&d.r, seed);
	d.cps = cpm / 60;
	d.dl = xalloc(DLMAX * sizeof *d.dl);
	start = d.t0 = mono_us();
	d.clk = now_ms() / 1000 + llround(off);
	for (i = 0; i < hist; i++)
		for (k = 0; k < 50; k++)
			dlput(&d, (uint32_t)(d.clk - (hist - i) * 3600 + k * 60), d.cnt - (uint32_t)((hist - i) * 5000) + k * 40, k == 0);
	d.next = d.t0 + (int64_t)(rexp(&d.r) / d.cps * 1e6);
	d.lastp = d.t0 - 1000000;
	d.nextlog = d.t0 + d.logs * 1000000LL;
	if (d.logs)
		dlput(&d, devtime(&d, d.t0), d.cnt, 1);
	pty();
	while (!quit && (T <= 0 || mono_us() - start < T * 1e6)) {
		p.fd = mfd;
		p.events = POLLIN;
		k = poll(&p, 1, 100);
		advance(&d, mono_us());
		if (k <= 0 || read(mfd, &ch, 1) != 1)
			continue;
		if (ch >= ' ') {
			if (n < (int)sizeof q - 1)
				q[n++] = ch;
			continue;
		}
		if (ch != '\r')
			continue;
		q[n] = 0;
		n = 0;
		req++;
		now = mono_us();
		advance(&d, now);
		{
			int f[LEN(fname)];
			long a[LEN(fname)];
			size_t o;
			memset(f, 0, sizeof f);
			memset(a, 0, sizeof a);
			for (i = 0; i < nfl; i++)
				if (fl[i].every ? req % fl[i].at == 0 : req == fl[i].at) {
					f[fl[i].kind] = 1;
					a[fl[i].kind] = fl[i].arg;
				}
			if (f[FRESET])
				d.cnt = 0;
			if (f[FSET])
				d.cnt = (uint32_t)a[FSET];
			if (f[FCLOCK]) {
				d.clk += a[FCLOCK];
				dlput(&d, devtime(&d, now), d.cnt, 0);
			}
			if (f[FGONE]) {
				unpty();
				w = mono_us() + a[FGONE] * 1000;
				while (!quit && mono_us() < w)
					msleep(5);
				pty();
				continue;
			}
			if (f[FDROP])
				continue;
			answer(&d, q, now, f[FTRUNC]);
			if (f[FDELAY])
				msleep((int)a[FDELAY]);
			if (f[FLATE])
				msleep((int)(a[FLATE] ? a[FLATE] : 1500));
			if (f[FSTALE] && wrall(mfd, last, strlen(last)) < 0)
				continue;
			if (f[FCORR])
				for (i = 1; i < (int)on - 2; i += 3)
					obuf[i] ^= 0x55;
			if (f[FNUL])
				obuf[on / 2] = 0;
			for (o = 0; o < on && !quit; ) {
				size_t m = f[FFRAG] ? 1 : on - o > 512 ? 512 : on - o;
				ssize_t z = write(mfd, obuf + o, m);
				if (z < 0) {
					if (errno != EAGAIN)
						break;
					msleep(1);
					if (mono_us() - now > 5000000)
						break;
					continue;
				}
				o += z;
				if (f[FFRAG])
					msleep(3);
			}
			if (f[FDOUBLE] && on < 100 && wrall(mfd, obuf, on) < 0)
				continue;
			if (on < sizeof last && on) {
				memcpy(last, obuf, on);
				last[on] = 0;
			}
		}
	}
	unpty();
	free(d.dl);
	free(obuf);
	return EOK;
}
