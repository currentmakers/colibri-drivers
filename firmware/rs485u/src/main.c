/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * Co-processor firmware for Colibri RS485U: a Modbus RTU master on each of
 * its two RS-485 ports, scanning third-party remote I/O as the site
 * descriptor says (colibri-manifest/modbus-remote-io.md).
 *
 * The MCU module configures the segments, writes values and collects the
 * changed ones with the commands of include/coprocessor/rs485u.h (proto.c).
 * Build with -DRS485U_BENCH=ON for a built-in scan table on port 1 instead.
 */
#include <zephyr/kernel.h>

#include "coprocessor/rs485u.h"
#include "registers.h"
#include "segment.h"
#include "watchdog.h"

#define MODEL_ID 12
#define FIRMWARE_VERSION 0x0002 /* 0.2: the command protocol */
#define LOOP_MS 50
#define HEARTBEAT_LIMIT_MS 3000 /* longer than a transaction and its retry */

/* Modbus RTU's default: 9600 baud, even parity, 1 stop bit. */
static const struct proto_serial default_serial = {
	.baud = 9600, .parity = 2, .stop_bits = 1, .timeout_ms = 200};

#ifdef RS485U_BENCH
/* Bench table: on port 1, unit 1, holding registers 0-9 in the high group
 * and input registers 0-3 normal; a power-up value of 1 in holding 100. */
static void bench_table(struct scan_segment *s)
{
	int d = scan_add_device(s, 1, 10 * 60000u);
	uint16_t one = 1;
	scan_add_item(s, d, SCAN_HOLDING, 0, 10, SCAN_HIGH);
	scan_add_item(s, d, SCAN_INPUT, 0, 4, SCAN_NORMAL);
	scan_add_power_up(s, d, SCAN_HOLDING, 100, 1, &one);
}
#endif

static void publish_status(void)
{
	for (size_t i = 0; i < RS485U_SEGMENTS; i++) {
		struct segment *seg = &segments[i];
		uint8_t base = (uint8_t)RS485U_REG_SEGMENT(i);
		uint8_t online = 0;
		k_mutex_lock(&seg->lock, K_FOREVER);
		const struct scan_segment *s = &seg->scan;
		for (uint8_t d = 0; d < s->device_count; d++) {
			online += s->devices[d].online ? 1 : 0;
		}
		uint8_t devices = s->device_count;
		uint16_t items = s->item_count;
		uint32_t counters[3] = {s->transactions, s->failures, s->exceptions};
		k_mutex_unlock(&seg->lock);
		registers_set_u8(base + RS485U_SEGMENT_DEVICES, devices);
		registers_set_u8(base + RS485U_SEGMENT_ONLINE, online);
		registers_set(base + RS485U_SEGMENT_ITEMS, &items, 2);
		registers_set(base + RS485U_SEGMENT_TRANSACTIONS, counters, sizeof(counters));
	}
}

static void lock(int s)
{
	k_mutex_lock(&segments[s].lock, K_FOREVER);
}

static void unlock(int s)
{
	k_mutex_unlock(&segments[s].lock);
}

static int serial(int s, const struct proto_serial *p)
{
	return segment_configure(&segments[s], p);
}

static uint32_t now_ms(void)
{
	return k_uptime_get_32();
}

static const struct proto_ops ops = {lock, unlock, serial, now_ms};

/* A command from the MCU module: handled, and its response published as one
 * update, so a read of it is never half old, half new. */
static void handle(const struct registers_write *w)
{
	static uint8_t response[RS485U_RESPONSE_HEADER + RS485U_RESPONSE_MAX];
	struct scan_segment *scans[PROTO_SEGMENTS] = {&segments[0].scan, &segments[1].scan};
	if (w->reg != RS485U_REG_COMMAND) {
		return; /* nothing else is writable */
	}
	size_t length = proto_handle(scans, &ops, w->data, w->length, response);
	registers_set(RS485U_REG_RESPONSE, response, length);
}

static bool segments_alive(void)
{
	uint32_t now = k_uptime_get_32();
	for (size_t i = 0; i < RS485U_SEGMENTS; i++) {
		if (now - segments[i].heartbeat_ms > HEARTBEAT_LIMIT_MS) {
			return false;
		}
	}
	return true;
}

int main(void)
{
	for (size_t i = 0; i < RS485U_SEGMENTS; i++) {
		k_mutex_init(&segments[i].lock);
		scan_init(&segments[i].scan);
	}
#ifdef RS485U_BENCH
	bench_table(&segments[0].scan);
#endif
	for (size_t i = 0; i < RS485U_SEGMENTS; i++) {
		scan_start(&segments[i].scan, k_uptime_get_32()); /* power-up values go out */
	}
	segments_start();
	for (size_t i = 0; i < RS485U_SEGMENTS; i++) {
		segment_configure(&segments[i], &default_serial);
	}
	registers_init(MODEL_ID, FIRMWARE_VERSION);
	/* Longer than a SERIAL command can wait for a transaction on the bus
	 * (a timeout of up to 2 s). */
	watchdog_start(5000);

	while (true) {
		publish_status();
		registers_tick();
		/* A stuck segment thread stops the feeding: the watchdog restarts. */
		if (segments_alive()) {
			watchdog_feed();
		}
		struct registers_write w;
		if (registers_next_write(&w, K_MSEC(LOOP_MS)) == 0) {
			handle(&w);
		}
	}
	return 0;
}
