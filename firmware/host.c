/*
 * Copyright (C) 2026 Ivan Gaydardzhiev
 * SPDX-License-Identifier: GPL-3.0-only
 */

#define _GNU_SOURCE
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "measurements/datalog.h"
#include "measurements/pulselog.h"
#include "peripherals/comm.h"

const char *const commId = "Rad Pro simulator;Rad Pro host harness";
static int m, stall;
static uint32_t count;
static double next, rate, start;
static FILE *truth;
static volatile sig_atomic_t stop;
static uint64_t seed = 88172645463325252ull;

static double
now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1e6 + t.tv_nsec / 1e3 - start;
}

static double
uni(void)
{
	seed ^= seed << 13;
	seed ^= seed >> 7;
	seed ^= seed << 17;
	return ((seed >> 11) + 0.5) / 9007199254740992.0;
}

static void
pulses(void)
{
	double t = now();

	while (next <= t) {
		uint32_t k = (uint32_t)(uint64_t)(next + 4294000000.0);
		addPulseLogTick(k, 0);
		count++;
		fprintf(truth, "%u\n", k);
		next += 100 - log(uni()) / rate * 1e6;
	}
}

uint32_t getPulseLogTime(void) { return (uint32_t)(uint64_t)(now() + 4294000000.0); }
uint32_t getTubePulseCount(void) { return count; }
uint32_t getDeviceTime(void) { return (uint32_t)time(0); }
float getTubeSensitivity(void) { return 153.8f; }
float getTubeDeadTime(void) { return 0.0001f; }
float getTubeDeadTimeCompensation(void) { return 0; }
float getInstantaneousRate(void) { return (float)rate; }
float getBatteryVoltage(void) { return 3.9f; }
const char *getTubeType(void) { return "harness"; }
float getDeviceTimeZone(void) { return 0; }
uint32_t getTubeTime(void) { return 0; }
float getTubeHVFrequency(void) { return 0; }
float getTubeHVDutyCycle(void) { return 0; }
bool setTubeHVFrequency(float v) { (void)v; abort(); }
bool setTubeHVDutyCycle(float v) { (void)v; abort(); }
bool setDeviceTime(uint32_t v) { (void)v; abort(); }
bool setDeviceTimeZone(float v) { (void)v; abort(); }
void setTubeTime(uint32_t v) { (void)v; abort(); }
void setTubePulseCount(uint32_t v) { (void)v; abort(); }
void writeDatalogTimeChange(void) { abort(); }
void clearDatalog(void) { abort(); }
bool startDatalogRead(void) { return false; }
void stopDatalogRead(void) { }
bool isDatalogReadActive(void) { return false; }
bool readDatalog(DatalogRecord *r) { (void)r; return false; }
bool isPoweredOn(void) { return true; }
void powerOn(void) { abort(); }
void powerOff(void) { abort(); }
bool isUSBPowered(void) { return true; }
int32_t getRNGByte(void) { return -1; }
void getDeviceId(char *s) { strcat(s, "0123456789abcdef"); }
void initCommHardware(void) { }
void openComm(void) { clearComm(true); }
void closeComm(void) { clearComm(false); }
void transmitComm(void) { comm.state = COMM_TX; }

void
pollComm(void)
{
	char b[64];
	ssize_t n, i;

	if (comm.state == COMM_RX) {
		n = read(m, b, sizeof b);
		for (i = 0; i < n; i++)
			if (receiveCommChar(b[i]))
				break;
	} else if (comm.state == COMM_TX) {
		n = strlen(comm.buffer);
		if (n > 63)
			abort();
		if (n && write(m, comm.buffer, n) != n)
			abort();
		endCommTransmit();
	}
}

static void
onstop(int s)
{
	(void)s;
	stop = 1;
}

int
main(int argc, char **argv)
{
	struct termios t;
	struct pollfd p;
	int s;
	double hold = 0;

	if (argc < 4) {
		fprintf(stderr, "usage: host <link> <pulses per second> <file of true ticks> [ms: ignore the host once for this long]\n");
		return 2;
	}
	rate = atof(argv[2]);
	truth = fopen(argv[3], "w");
	stall = argc > 4 ? atoi(argv[4]) : 0;
	m = posix_openpt(O_RDWR | O_NOCTTY);
	if (!truth || m < 0 || grantpt(m) || unlockpt(m))
		return 1;
	s = open(ptsname(m), O_RDWR | O_NOCTTY);
	tcgetattr(s, &t);
	cfmakeraw(&t);
	tcsetattr(s, TCSANOW, &t);
	fcntl(m, F_SETFL, O_NONBLOCK);
	signal(SIGTERM, onstop);
	start = 0;
	start = now();
	if (symlink(ptsname(m), argv[1]))
		return 1;
	p.fd = m;
	p.events = POLLIN;
	while (!stop) {
		pulses();
		if (stall && now() > 3e6 && !hold)
			hold = now() + stall * 1e3;
		if (now() < hold) {
			usleep(500);
			continue;
		}
		updateComm();
		if (comm.state == COMM_RX)
			poll(&p, 1, 1);
	}
	fclose(truth);
	unlink(argv[1]);
	return 0;
}
