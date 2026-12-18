/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * Host test of the RS485U command protocol (src/proto.c): the MCU module's
 * view, through command bytes only, with the scheduler running against a
 * simulated device. From this directory:
 *   cc -std=c11 -Wall -Wextra -I../src -I../../../include test_proto.c \
 *      ../src/proto.c ../src/scan.c && ./a.out
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "coprocessor/rs485u.h"
#include "proto.h"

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

static struct scan_segment seg0, seg1;
static struct scan_segment *segs[PROTO_SEGMENTS] = {&seg0, &seg1};
static uint32_t now = 1000;
static int locks;
static struct proto_serial last_serial;
static int serial_calls;

static void lock(int s) { (void)s; locks++; }
static void unlock(int s) { (void)s; locks--; }
static int serial(int s, const struct proto_serial *p)
{
	(void)s;
	last_serial = *p;
	serial_calls++;
	return p->baud == 4800 ? -5 : 0; /* pretend 4800 fails */
}
static uint32_t now_ms(void) { return now; }
static const struct proto_ops ops = {lock, unlock, serial, now_ms};

static uint8_t resp[RS485U_RESPONSE_HEADER + RS485U_RESPONSE_MAX];
static uint8_t seq;

/* Sends a command: bytes after [seq][command][segment]. Returns the status. */
static int cmd(uint8_t command, uint8_t segment, int n, ...)
{
	uint8_t c[RS485U_COMMAND_MAX + 8];
	va_list ap;
	va_start(ap, n);
	c[0] = ++seq;
	c[1] = command;
	c[2] = segment;
	for (int i = 0; i < n; i++) {
		c[3 + i] = (uint8_t)va_arg(ap, int);
	}
	va_end(ap);
	size_t len = proto_handle(segs, &ops, c, (size_t)(3 + n), resp);
	CHECK(resp[0] == seq && resp[3] == command, "response header");
	CHECK(len == (size_t)(RS485U_RESPONSE_HEADER + resp[2]), "response length");
	CHECK(locks == 0, "lock left held");
	return (int8_t)resp[1];
}

static uint16_t r16(int at) { return (uint16_t)(resp[4 + at] | resp[5 + at] << 8); }

/* A simulated device at unit 7: holding registers. */
static uint16_t holding[512];
static bool present = true;

static void run(struct scan_segment *s, int n)
{
	for (int i = 0; i < n; i++) {
		struct scan_action a;
		scan_next(s, now, &a);
		now += 20;
		if (a.kind == SCAN_IDLE) {
			continue;
		}
		if (!present || a.unit != 7) {
			now += 200;
			scan_done(s, &a, SCAN_FAILED, 0, NULL, now);
			continue;
		}
		if (a.kind == SCAN_READ) {
			scan_done(s, &a, SCAN_OK, 0, &holding[a.address], now);
		} else {
			memcpy(&holding[a.address], a.data, a.count * 2);
			scan_done(s, &a, SCAN_OK, 0, NULL, now);
		}
	}
}

static void configure(void)
{
	CHECK(cmd(RS485U_CLEAR, 0, 0) == RS485U_OK, "clear");
	/* 19200 8E1, timeout 150 ms, 1 retry, probe every 5 s. */
	CHECK(cmd(RS485U_SERIAL, 0, 11, 0x00, 0x4B, 0, 0, 2, 1, 150, 0, 1, 5, 0) == RS485U_OK,
	      "serial");
	CHECK(last_serial.baud == 19200 && last_serial.parity == 2 && last_serial.timeout_ms == 150,
	      "serial passed on");
	CHECK(seg0.probe_interval_ms == 5000 && seg0.retries == 1, "probe/retries");
	CHECK(cmd(RS485U_DEVICE, 0, 3, 7, 10, 0) == RS485U_OK && resp[4] == 0 && resp[2] == 1,
	      "device");
	CHECK(seg0.devices[0].resend_after_ms == 600000, "resend minutes");
	/* Item 0: holding 0..1 high. Item 1: holding 300..355 (56) low. */
	CHECK(cmd(RS485U_ITEM, 0, 6, 0, 3, 0, 2, 0, 0) == RS485U_OK && r16(0) == 0, "item 0");
	CHECK(cmd(RS485U_ITEM, 0, 6, 0, 3, 2, 56, 0x2C, 0x01) == RS485U_OK && r16(0) == 1, "item 1");
	CHECK(cmd(RS485U_ITEM, 0, 6, 0, 3, 2, 57, 0, 0) == RS485U_E_ARGUMENT, "57 registers");
	/* Power-up: holding 100 = 0x1234. */
	CHECK(cmd(RS485U_POWER_UP, 0, 7, 0, 3, 1, 100, 0, 0x34, 0x12) == RS485U_OK, "power-up");
	CHECK(cmd(RS485U_START, 0, 0) == RS485U_OK, "start");
}

static void values_and_changes(void)
{
	for (int i = 0; i < 356; i++) {
		holding[i] = (uint16_t)(i * 3);
	}
	run(&seg0, 4); /* power-up, then reads */
	CHECK(holding[100] == 0x1234, "power-up value not written: %x", holding[100]);
	run(&seg0, 6);
	/* Both items changed: item 0 (8 bytes) and item 1 (116 bytes) don't fit
	 * together, so item 0 comes first and "more" is set. */
	CHECK(cmd(RS485U_CHANGES, 0, 0) == RS485U_OK, "changes");
	CHECK((resp[4] & 1) == 1, "device 0 online");
	CHECK(resp[8] == 1 && resp[9] == 1, "first page: %u records, more %u", resp[8], resp[9]);
	CHECK(r16(6) == 0 && resp[12] == 2 && r16(10) == 0 && r16(12) == 3, "item 0 record");
	CHECK(cmd(RS485U_CHANGES, 0, 0) == RS485U_OK && resp[8] == 1 && resp[9] == 0 &&
	      r16(6) == 1 && resp[12] == 56 && r16(10 + 2 * 55) == 355 * 3,
	      "second page: item 1 with 56 words");
	CHECK(resp[2] == 6 + 4 + 112, "second page length %u", resp[2]);
	CHECK(cmd(RS485U_CHANGES, 0, 0) == RS485U_OK && resp[8] == 0 && resp[9] == 0,
	      "nothing changed");
	holding[1] = 999;
	run(&seg0, 3);
	CHECK(cmd(RS485U_CHANGES, 0, 0) == RS485U_OK && resp[8] == 1 && r16(12) == 999,
	      "change of item 0");
	/* READ any time. */
	CHECK(cmd(RS485U_READ, 0, 2, 0, 0) == RS485U_OK && resp[4] == 2 && resp[6] == 1 &&
	      r16(6) == 999,
	      "read item 0");
	CHECK(cmd(RS485U_READ, 0, 2, 9, 0) == RS485U_E_ARGUMENT, "read of a missing item");
}

static void writes(void)
{
	CHECK(cmd(RS485U_WRITE, 0, 9, 0, 3, 2, 50, 0, 1, 0, 2, 0) == RS485U_OK, "write 2 words");
	run(&seg0, 1);
	CHECK(holding[50] == 1 && holding[51] == 2, "write not done first");
	CHECK(cmd(RS485U_WRITE, 0, 7, 0, 2, 1, 50, 0, 1, 0) == RS485U_E_ARGUMENT,
	      "write to input registers");
	CHECK(cmd(RS485U_WRITE, 0, 7, 0, 3, 13, 50, 0, 1, 0) == RS485U_E_ARGUMENT, "13 words");
	CHECK(cmd(RS485U_WRITE, 0, 7, 0, 3, 2, 50, 0, 1, 0) == RS485U_E_ARGUMENT,
	      "fewer words than count");
	int busy = 0;
	for (int i = 0; i < SCAN_WRITE_QUEUE + 1; i++) {
		busy += cmd(RS485U_WRITE, 0, 7, 0, 3, 1, 200 + i, 0, 5, 0) == RS485U_E_BUSY;
	}
	CHECK(busy == 1, "queue full reported %d times", busy);
}

static void offline_status(void)
{
	present = false;
	run(&seg0, 40);
	CHECK(cmd(RS485U_CHANGES, 0, 0) == RS485U_OK && (resp[4] & 1) == 0, "device offline");
	present = true;
	now += 6000;
	run(&seg0, 20);
	CHECK(cmd(RS485U_CHANGES, 0, 0) == RS485U_OK && (resp[4] & 1) == 1, "device back");
}

static void errors_and_clear(void)
{
	CHECK(cmd(RS485U_SERIAL, 1, 11, 0xC0, 0x12, 0, 0, 0, 1, 100, 0, 1, 1, 0) == RS485U_E_SERIAL,
	      "serial failure reported");
	CHECK(cmd(RS485U_SERIAL, 1, 11, 0x80, 0x25, 0, 0, 3, 1, 100, 0, 1, 1, 0) ==
		      RS485U_E_ARGUMENT,
	      "parity 3");
	CHECK(cmd(RS485U_START, 2, 0) == RS485U_E_SEGMENT, "segment 2");
	CHECK(cmd(42, 0, 0) == RS485U_E_COMMAND, "unknown command");
	CHECK(cmd(RS485U_DEVICE, 0, 1, 7) == RS485U_E_ARGUMENT, "short arguments");
	CHECK(cmd(RS485U_DEVICE, 1, 3, 7, 0, 0) == RS485U_OK, "same unit on segment 2");
	/* CLEAR while a read is on the bus: its result is ignored. */
	struct scan_action a;
	scan_next(&seg0, now, &a);
	CHECK(a.kind == SCAN_READ, "a read in flight");
	CHECK(cmd(RS485U_CLEAR, 0, 0) == RS485U_OK && seg0.item_count == 0, "clear");
	scan_done(&seg0, &a, SCAN_OK, 0, holding, now);
	CHECK(seg0.transactions == 0, "stale result counted");
	CHECK(cmd(RS485U_CHANGES, 0, 0) == RS485U_OK && resp[8] == 0, "changes after clear");
}

int main(void)
{
	configure();
	values_and_changes();
	writes();
	offline_status();
	errors_and_clear();
	printf(failures ? "%d failures\n" : "all protocol tests passed\n", failures);
	return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
