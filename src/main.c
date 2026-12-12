/*
 * Copyright (C) 2026 Ivan Gaydardzhiev
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "rs.h"

static const char hkeys[] =
	"usage: radscope keys\n"
	"print the record keys and their value names\n";

static int
ckeys(int argc, char **argv)
{
	const struct key *k;

	if (cmdhelp(argc, argv, hkeys))
		return EOK;
	for (k = schema; k->name; k++)
		printf("%s\t%s\n", k->name, k->vals);
	return fin();
}

static int chelp(int argc, char **argv);

static const struct {
	const char *n;
	int (*f)(int, char **);
	const char *d;
} cmds[] = {
	{"src", csrc, "acquire: gc03, gps, gpx, cmd, fake"},
	{"emu", cemu, "emulate a Rad Pro device on a pseudo-terminal"},
	{"log", carch, "write the raw archive"},
	{"merge", cmerge, "merge streams in time order"},
	{"replay", creplay, "play an archive"},
	{"tee", ctee, "save a stream and pass it on"},
	{"serve", cserve, "offer a stream on a socket"},
	{"sub", csub, "read a stream from a socket"},
	{"derive", cderive, "recompute derived records from raw ones"},
	{"stat", cstat, "pooled rates, intervals, baseline, verdicts"},
	{"detect", cdetect, "sequential detectors and their calibration"},
	{"calc", ccalc, "evaluate one statistical function"},
	{"char", cchar, "characterise an instrument"},
	{"verify", cverify, "judge recorded runs against doc/accept.md"},
	{"c", cc, "compile or disassemble a program"},
	{"run", crun, "run a program on a stream"},
	{"view", cview, "draw a stream: strip, rain, hist, grid, health, map, ..."},
	{"ui", cui, "console with panes"},
	{"cells", ccells, "bin counts and positions into map cells"},
	{"export", cexport, "export cells as GeoJSON"},
	{"geo", cgeo, "compile and inspect basemaps"},
	{"state", cstate, "keep a state directory current"},
	{"alert", calert, "evaluate alert conditions and run a hook"},
	{"bench", cbench, "measure rendering and throughput"},
	{"keys", ckeys, "print the record keys"},
	{"help", chelp, "this text"},
	{0, 0, 0}
};

static int
chelp(int argc, char **argv)
{
	int i;

	(void)argc;
	(void)argv;
	printf("radscope %s\nusage: radscope <command> [options]\n\n", VERSION);
	for (i = 0; cmds[i].n; i++)
		printf("  %-8s %s\n", cmds[i].n, cmds[i].d);
	printf("\n`radscope <command> -h` explains each. The program also looks at its own name,\n"
		"so a link called `stat' or `radscope-stat' runs the command stat.\n"
		"exit status: 0 success, 1 failure, 2 usage, 3 test or verification failed\n");
	return fin();
}

extern const char *const vnames[];

int
main(int argc, char **argv)
{
	const char *b = strrchr(argv[0], '/');
	int i;

	b = b ? b + 1 : argv[0];
	if (!strncmp(b, "radscope-", 9))
		b += 9;
	if (!strncmp(b, "radscope", 8)) {
		if (argc < 2) {
			chelp(0, 0);
			return EUSE;
		}
		argv++;
		argc--;
		b = argv[0];
	}
	if (!strcmp(b, "-h") || !strcmp(b, "--help"))
		return chelp(0, 0);
	argv0 = b;
	for (i = 0; cmds[i].n; i++)
		if (!strcmp(b, cmds[i].n))
			return cmds[i].f(argc, argv);
	for (i = 0; vnames[i]; i++)
		if (!strcmp(b, vnames[i])) {
			char **v = xalloc((argc + 2) * sizeof *v);
			v[0] = "view";
			v[1] = (char *)vnames[i];
			memcpy(v + 2, argv + 1, (argc - 1) * sizeof *v);
			return cview(argc + 1, v);
		}
	fprintf(stderr, "radscope: unknown command %s; try radscope help\n", b);
	return EUSE;
}
