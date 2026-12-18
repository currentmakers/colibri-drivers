/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * Host test of the RS485U scheduler (src/scan.c) against simulated Modbus
 * devices:
 *   cc -std=c11 -Wall -Wextra -I../src test_scan.c ../src/scan.c && ./a.out
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "scan.h"

static int failures;

#define CHECK(cond, ...)                                                                           \
	do {                                                                                       \
		if (!(cond)) {                                                                     \
			printf("FAIL %s:%d: ", __FILE__, __LINE__);                                \
			printf(__VA_ARGS__);                                                       \
			printf("\n");                                                              \
			failures++;                                                                \
		}                                                                                  \
	} while (0)

/* ---- Simulated bus ---------------------------------------------------- */

struct sim_device {
	bool present;
	uint16_t holding[256];
	uint16_t input[256];
	uint16_t coils[256];
	uint16_t illegal_from; /* addresses at or above give exception 2 */
};

static struct sim_device sim[SCAN_MAX_DEVICES + 1]; /* by unit */
static uint32_t now;
static char trace[4096]; /* what went on the bus, e.g. "R1 W5 P3 " */

static void bus_reset(void)
{
	memset(sim, 0, sizeof(sim));
	for (int i = 0; i <= SCAN_MAX_DEVICES; i++) {
		sim[i].present = true;
		sim[i].illegal_from = 0xFFFF;
	}
	trace[0] = 0;
	now = 1000;
}

static uint16_t *table_of(struct sim_device *d, uint8_t table)
{
	return table == SCAN_HOLDING ? d->holding : table == SCAN_INPUT ? d->input : d->coils;
}

/* One transaction: does it on the simulated bus and reports it. Returns the
 * kind for convenience. */
static enum scan_kind step(struct scan_segment *s)
{
	struct scan_action a;
	scan_next(s, now, &a);
	char t[16];
	const char *k = a.kind == SCAN_READ ? "R" : a.kind == SCAN_WRITE ? "W" : "P";
	if (a.kind == SCAN_IDLE) {
		strcat(trace, ". ");
		now += 50;
		return a.kind;
	}
	snprintf(t, sizeof(t), "%s%u ", k, a.kind == SCAN_READ ? a.index : a.address);
	strcat(trace, t);
	struct sim_device *d = &sim[a.unit];
	uint16_t data[SCAN_MAX_COUNT];
	now += 20;
	if (!d->present) {
		now += 200; /* the timeout */
		scan_done(s, &a, SCAN_FAILED, 0, NULL, now);
	} else if (a.address + a.count > d->illegal_from) {
		scan_done(s, &a, SCAN_EXCEPTION, 2, NULL, now);
	} else {
		uint16_t *tab = table_of(d, a.table);
		if (a.kind == SCAN_READ) {
			memcpy(data, &tab[a.address], a.count * sizeof(uint16_t));
		} else {
			memcpy(&tab[a.address], a.data, a.count * sizeof(uint16_t));
		}
		scan_done(s, &a, SCAN_OK, 0, data, now);
	}
	return a.kind;
}

static void steps(struct scan_segment *s, int n)
{
	trace[0] = 0;
	for (int i = 0; i < n; i++) {
		step(s);
	}
}

/* ---- Tests ------------------------------------------------------------- */

static void scan_order(void)
{
	static struct scan_segment s;
	bus_reset();
	scan_init(&s);
	int d = scan_add_device(&s, 1, 60000);
	/* Items 0-1 high, 2-4 normal, 5-6 low, interleaved in the table. */
	scan_add_item(&s, d, SCAN_HOLDING, 0, 1, SCAN_HIGH);
	scan_add_item(&s, d, SCAN_HOLDING, 1, 1, SCAN_HIGH);
	scan_add_item(&s, d, SCAN_HOLDING, 2, 1, SCAN_NORMAL);
	scan_add_item(&s, d, SCAN_HOLDING, 3, 1, SCAN_NORMAL);
	scan_add_item(&s, d, SCAN_HOLDING, 4, 1, SCAN_NORMAL);
	scan_add_item(&s, d, SCAN_HOLDING, 5, 1, SCAN_LOW);
	scan_add_item(&s, d, SCAN_HOLDING, 6, 1, SCAN_LOW);
	scan_start(&s, now);
	steps(&s, 25);
	const char *want = "R0 R1 R2 R0 R1 R3 R0 R1 R4 R5 R0 R1 R2 R0 R1 R3 R0 R1 R4 R6 "
			   "R0 R1 R2 R0 R1 ";
	CHECK(strcmp(trace, want) == 0, "order\n  got  %s\n  want %s", trace, want);

	/* Without high items: normal, normal, ..., then a low one. */
	static struct scan_segment t;
	scan_init(&t);
	d = scan_add_device(&t, 1, 60000);
	scan_add_item(&t, d, SCAN_INPUT, 0, 1, SCAN_NORMAL);
	scan_add_item(&t, d, SCAN_INPUT, 1, 1, SCAN_NORMAL);
	scan_add_item(&t, d, SCAN_INPUT, 2, 1, SCAN_LOW);
	scan_start(&t, now);
	steps(&t, 7);
	want = "R0 R1 R2 R0 R1 R2 R0 ";
	CHECK(strcmp(trace, want) == 0, "no high\n  got  %s\n  want %s", trace, want);

	/* Only high items: the high list over and over. */
	static struct scan_segment u;
	scan_init(&u);
	d = scan_add_device(&u, 1, 60000);
	scan_add_item(&u, d, SCAN_COIL, 0, 8, SCAN_HIGH);
	scan_start(&u, now);
	steps(&u, 3);
	CHECK(strcmp(trace, "R0 R0 R0 ") == 0, "only high: %s", trace);

	/* Nothing to do: idle. */
	static struct scan_segment e;
	scan_init(&e);
	scan_start(&e, now);
	steps(&e, 2);
	CHECK(strcmp(trace, ". . ") == 0, "empty: %s", trace);
}

static void writes_jump_the_queue(void)
{
	static struct scan_segment s;
	bus_reset();
	scan_init(&s);
	int d = scan_add_device(&s, 3, 60000);
	scan_add_item(&s, d, SCAN_HOLDING, 10, 2, SCAN_HIGH);
	scan_start(&s, now);
	steps(&s, 2);
	uint16_t v = 7;
	scan_write(&s, d, SCAN_HOLDING, 40, 1, &v);
	v = 8;
	scan_write(&s, d, SCAN_HOLDING, 41, 1, &v);
	v = 9; /* replaces the pending 7 at 40 */
	scan_write(&s, d, SCAN_HOLDING, 40, 1, &v);
	steps(&s, 4);
	CHECK(strcmp(trace, "W40 W41 R0 R0 ") == 0, "writes first: %s", trace);
	CHECK(sim[3].holding[40] == 9 && sim[3].holding[41] == 8, "written %u %u",
	      sim[3].holding[40], sim[3].holding[41]);

	/* A value written while its write is on the bus is sent after it. */
	struct scan_action a;
	v = 1;
	scan_write(&s, d, SCAN_HOLDING, 50, 1, &v);
	scan_next(&s, now, &a);
	v = 2;
	scan_write(&s, d, SCAN_HOLDING, 50, 1, &v);
	scan_done(&s, &a, SCAN_OK, 0, NULL, now);
	steps(&s, 1);
	CHECK(strcmp(trace, "W50 ") == 0 && sim[3].holding[50] == 2, "in-flight coalesce: %s %u",
	      trace, sim[3].holding[50]);

	/* A full queue refuses. */
	int refused = 0;
	for (int i = 0; i < SCAN_WRITE_QUEUE + 2; i++) {
		refused += scan_write(&s, d, SCAN_HOLDING, (uint16_t)(100 + i), 1, &v) < 0;
	}
	CHECK(refused == 2, "refused %d", refused);
	CHECK(scan_write(&s, d, SCAN_INPUT, 0, 1, &v) < 0, "input registers are read-only");
}

static void offline_and_back(void)
{
	static struct scan_segment s;
	bus_reset();
	scan_init(&s);
	int a = scan_add_device(&s, 1, 60000);
	int b = scan_add_device(&s, 2, 60000);
	scan_add_item(&s, a, SCAN_HOLDING, 0, 1, SCAN_HIGH);
	scan_add_item(&s, b, SCAN_HOLDING, 0, 1, SCAN_HIGH);
	scan_start(&s, now);
	sim[2].present = false;
	steps(&s, 4);
	/* R1 fails, is retried at once, then device 2 is offline. */
	CHECK(strcmp(trace, "R0 R1 R1 R0 ") == 0, "retry: %s", trace);
	CHECK(!s.devices[b].online && s.devices[b].status_changed, "device 2 not offline");
	steps(&s, 5);
	CHECK(strcmp(trace, "R0 R0 R0 R0 R0 ") == 0, "offline skipped: %s", trace);
	/* A probe every probe interval (10 s). */
	now += 10000;
	steps(&s, 3);
	CHECK(strcmp(trace, "R1 R0 R0 ") == 0, "probe (one, then skipped again): %s", trace);
	CHECK(!s.devices[b].online, "probe failure must not bring it back");
	/* A write to the offline device waits for it. */
	uint16_t v = 42;
	scan_write(&s, b, SCAN_HOLDING, 5, 1, &v);
	steps(&s, 2);
	CHECK(strcmp(trace, "R0 R0 ") == 0, "write to offline sent: %s", trace);
	sim[2].present = true;
	now += 10000; /* the write is the probe */
	steps(&s, 3);
	CHECK(strcmp(trace, "W5 R1 R0 ") == 0, "back: %s", trace);
	CHECK(s.devices[b].online && sim[2].holding[5] == 42, "device 2 not back");
}

static void power_up_values(void)
{
	static struct scan_segment s;
	bus_reset();
	scan_init(&s);
	int d = scan_add_device(&s, 5, 5 * 60000); /* resend after 5 minutes */
	scan_add_item(&s, d, SCAN_HOLDING, 0, 1, SCAN_HIGH);
	uint16_t p1[2] = {11, 12}, p2 = 13;
	scan_add_power_up(&s, d, SCAN_HOLDING, 100, 2, p1);
	scan_add_power_up(&s, d, SCAN_COIL, 3, 1, &p2);
	scan_start(&s, now);
	steps(&s, 3);
	CHECK(strcmp(trace, "P100 P3 R0 ") == 0, "at start-up: %s", trace);
	CHECK(sim[5].holding[100] == 11 && sim[5].holding[101] == 12 && sim[5].coils[3] == 13,
	      "power-up values not written");

	/* A short outage (2 minutes) does not resend them. */
	sim[5].present = false;
	steps(&s, 2); /* fail, retry: offline */
	now += 2 * 60000;
	sim[5].present = true;
	steps(&s, 2);
	CHECK(strcmp(trace, "R0 R0 ") == 0, "short outage: %s", trace);

	/* A long one (6 minutes) does, before anything else. */
	sim[5].present = false;
	sim[5].holding[100] = 0;
	steps(&s, 2);
	now += 6 * 60000;
	sim[5].present = true;
	steps(&s, 4);
	CHECK(strcmp(trace, "R0 P100 P3 R0 ") == 0, "long outage: %s", trace);
	CHECK(sim[5].holding[100] == 11, "not resent");

	/* A device absent at start-up gets them when it first answers. */
	static struct scan_segment t;
	bus_reset();
	scan_init(&t);
	d = scan_add_device(&t, 6, 60 * 60000);
	scan_add_item(&t, d, SCAN_HOLDING, 0, 1, SCAN_HIGH);
	scan_add_power_up(&t, d, SCAN_HOLDING, 7, 1, &p2);
	sim[6].present = false;
	scan_start(&t, now);
	steps(&t, 3);
	CHECK(strcmp(trace, "P7 P7 . ") == 0, "absent at start-up: %s", trace);
	sim[6].present = true;
	now += 10000;
	steps(&t, 2);
	CHECK(strcmp(trace, "P7 R0 ") == 0 && sim[6].holding[7] == 13, "first answer: %s", trace);
}

static void changes_and_exceptions(void)
{
	static struct scan_segment s;
	bus_reset();
	scan_init(&s);
	int d = scan_add_device(&s, 9, 60000);
	scan_add_item(&s, d, SCAN_INPUT, 0, 2, SCAN_HIGH);
	scan_add_item(&s, d, SCAN_INPUT, 200, 4, SCAN_HIGH);
	sim[9].illegal_from = 202;
	scan_start(&s, now);
	steps(&s, 2);
	/* The first read of each item is a change; the exception is kept. */
	CHECK(scan_take_changed(&s) == 0 && scan_take_changed(&s) == 1 &&
	      scan_take_changed(&s) == -1, "first reads not reported");
	CHECK(s.items[1].exception == 2 && s.devices[d].online, "exception: device must stay online");
	steps(&s, 2);
	CHECK(scan_take_changed(&s) == -1, "no change reported a change");
	sim[9].input[1] = 1234;
	steps(&s, 2);
	CHECK(scan_take_changed(&s) == 0 && s.values[s.items[0].value + 1] == 1234,
	      "change not reported");
	sim[9].illegal_from = 0xFFFF;
	steps(&s, 2);
	CHECK(scan_take_changed(&s) == 1 && s.items[1].exception == 0, "exception cleared");
}

static void configuration_limits(void)
{
	static struct scan_segment s;
	scan_init(&s);
	CHECK(scan_add_device(&s, 0, 0) < 0 && scan_add_device(&s, 248, 0) < 0, "unit range");
	int d = scan_add_device(&s, 1, 0);
	CHECK(scan_add_item(&s, 5, SCAN_INPUT, 0, 1, SCAN_HIGH) < 0, "unknown device");
	CHECK(scan_add_item(&s, d, SCAN_INPUT, 0, 0, SCAN_HIGH) < 0, "zero count");
	CHECK(scan_add_item(&s, d, SCAN_INPUT, 0xFFFF, 2, SCAN_HIGH) < 0, "beyond the address range");
	uint16_t v = 0;
	CHECK(scan_add_power_up(&s, d, SCAN_DISCRETE, 0, 1, &v) < 0, "power-up to discrete inputs");
	int n = 0;
	while (scan_add_item(&s, d, SCAN_HOLDING, 0, SCAN_MAX_COUNT, SCAN_LOW) >= 0) {
		n++;
	}
	CHECK(n == SCAN_MAX_VALUES / SCAN_MAX_COUNT, "value store holds %d items", n);
}

int main(void)
{
	scan_order();
	writes_jump_the_queue();
	offline_and_back();
	power_up_values();
	changes_and_exceptions();
	configuration_limits();
	printf(failures ? "%d failures\n" : "all scan tests passed\n", failures);
	return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
