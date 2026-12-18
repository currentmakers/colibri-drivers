/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * The Modbus RTU master's scheduler for one RS-485 segment of the Colibri
 * RS485U (colibri-manifest/modbus-remote-io.md). Portable C: it decides what
 * goes on the bus next and keeps the results, and the caller does the I/O
 * (src/segment.c on the co-processor, tests/test_scan.c on a PC).
 *
 * It knows registers and bits, not variables: the MCU module resolves the
 * equipment and site descriptors into devices, read items (one Modbus request
 * each, merged registers included), power-up writes and their scan groups,
 * and decodes the raw values it gets back.
 *
 * Order (decided 2026-12-18):
 *   1. an immediate retry of a transaction that failed;
 *   2. power-up writes of a device that needs them (at start-up, and when it
 *      answers again after failing for longer than its resend time);
 *   3. writes from the host, oldest first; a write to an offline device waits
 *      until it is back;
 *   4. reads: the whole high list, then the next normal item, and each time
 *      the normal list has wrapped, the next low item. An offline device's
 *      items are skipped except for one probe every probe interval.
 * Values are 16-bit words; a coil or discrete input takes one word (0 or 1).
 */
#ifndef RS485U_SCAN_H
#define RS485U_SCAN_H

#include <stdbool.h>
#include <stdint.h>

#define SCAN_MAX_DEVICES 32
#define SCAN_MAX_ITEMS 128
#define SCAN_MAX_VALUES 512   /* words of read results */
#define SCAN_MAX_POWER_UP 48  /* power-up writes */
#define SCAN_MAX_POWER_UP_WORDS 96
#define SCAN_WRITE_QUEUE 16
#define SCAN_MAX_COUNT 56     /* registers or bits in one read: one item fits a
                                * response (include/coprocessor/rs485u.h) */
#define SCAN_MAX_WRITE 16     /* registers or bits in one write */

enum scan_table { SCAN_COIL, SCAN_DISCRETE, SCAN_INPUT, SCAN_HOLDING };
enum scan_group { SCAN_HIGH, SCAN_NORMAL, SCAN_LOW, SCAN_GROUPS };
enum scan_kind { SCAN_IDLE, SCAN_READ, SCAN_WRITE, SCAN_POWER_UP };

/* A transaction's outcome, as segment.c maps the Modbus client's return. */
enum scan_result {
	SCAN_OK,
	SCAN_FAILED,    /* no answer, or a garbled one: the device may be gone */
	SCAN_EXCEPTION, /* the device answered with a Modbus exception */
};

struct scan_device {
	uint8_t unit;             /* Modbus address 1-247 */
	bool online;
	bool need_power_up;
	bool answered;            /* has answered since start-up */
	uint8_t failures;         /* consecutive failed transactions */
	uint8_t status_changed;   /* online changed since the host last looked */
	uint32_t resend_after_ms; /* resend power-up values after an outage this long */
	uint32_t last_ok_ms;
	uint32_t next_probe_ms;
	uint16_t power_up_first;
	uint16_t power_up_count;
	uint16_t power_up_next;
};

struct scan_item {
	uint8_t device;
	uint8_t table;
	uint8_t group;
	uint8_t count;
	uint16_t address;
	uint16_t value;     /* its first word in scan_segment.values */
	uint8_t exception;  /* the last Modbus exception code, 0 if none */
	bool read;          /* has been read at least once */
};

struct scan_power_up {
	uint8_t device;
	uint8_t table;
	uint8_t count;
	uint16_t address;
	uint16_t data;      /* its first word in scan_segment.power_up_words */
};

struct scan_write {
	bool used;
	uint8_t device;
	uint8_t table;
	uint8_t count;
	uint16_t address;
	uint16_t generation; /* bumped when a newer value replaces the data */
	uint32_t sequence;   /* queue order */
	uint16_t data[SCAN_MAX_WRITE];
};

struct scan_action {
	enum scan_kind kind;
	uint8_t device;
	uint8_t unit;
	uint8_t table;
	uint8_t count;
	uint16_t address;
	uint16_t index;      /* read: the item; write: the queue slot; power-up: the entry */
	uint16_t generation; /* write: the data's generation when it was taken */
	uint16_t epoch;      /* scan_segment.epoch when it was taken */
	uint16_t data[SCAN_MAX_COUNT];
};

struct scan_segment {
	/* Configuration (scan_init and the scan_add_* calls). */
	uint8_t retries;            /* immediate retries before a device is offline */
	uint32_t probe_interval_ms; /* how often an offline device is tried */

	struct scan_device devices[SCAN_MAX_DEVICES];
	uint8_t device_count;
	struct scan_item items[SCAN_MAX_ITEMS];
	uint16_t item_count;
	uint16_t values[SCAN_MAX_VALUES];
	uint16_t value_count;
	uint32_t changed[(SCAN_MAX_ITEMS + 31) / 32]; /* item values changed */
	struct scan_power_up power_up[SCAN_MAX_POWER_UP];
	uint16_t power_up_count;
	uint16_t power_up_words[SCAN_MAX_POWER_UP_WORDS];
	uint16_t power_up_word_count;

	/* State. */
	uint16_t epoch;             /* bumped by scan_init and scan_start: an action
	                             * from before is ignored by scan_done */
	struct scan_write writes[SCAN_WRITE_QUEUE];
	uint32_t write_sequence;
	uint8_t phase;              /* enum scan_group: where the read cycle is */
	uint16_t position[SCAN_GROUPS];
	bool retry_pending;
	uint8_t attempt;            /* retries of the pending action so far */
	struct scan_action retry;

	/* Counters for the host. */
	uint32_t transactions;
	uint32_t failures;
	uint32_t exceptions;
};

void scan_init(struct scan_segment *s);

/* Configuration. Each returns the new index, or a negative number when the
 * table is full or the arguments are wrong. Items and power-up writes refer
 * to a device already added. */
int scan_add_device(struct scan_segment *s, uint8_t unit, uint32_t resend_after_ms);
int scan_add_item(struct scan_segment *s, uint8_t device, enum scan_table table,
		  uint16_t address, uint8_t count, enum scan_group group);
int scan_add_power_up(struct scan_segment *s, uint8_t device, enum scan_table table,
		      uint16_t address, uint8_t count, const uint16_t *data);

/* Restarts the scan and marks every device for its power-up writes (what
 * happens when the master powers up). Call after the configuration. */
void scan_start(struct scan_segment *s, uint32_t now_ms);

/* A write from the host (coils or holding registers). A pending write to the
 * same device, table, address and count gets the new data instead. 0, or
 * negative when the queue is full or the arguments are wrong. */
int scan_write(struct scan_segment *s, uint8_t device, enum scan_table table, uint16_t address,
	       uint8_t count, const uint16_t *data);

/* What goes on the bus next (SCAN_IDLE: nothing now). */
void scan_next(struct scan_segment *s, uint32_t now_ms, struct scan_action *a);

/* The outcome of the action scan_next gave. For a read, data holds the
 * values (a.count words). For an exception, code is its exception code. */
void scan_done(struct scan_segment *s, const struct scan_action *a, enum scan_result result,
	       uint8_t code, const uint16_t *data, uint32_t now_ms);

/* The next item whose values changed since it was last taken, clearing its
 * flag; -1 if none. */
int scan_take_changed(struct scan_segment *s);

/* The next changed item at or after from, without clearing it; -1 if none. */
int scan_next_changed(const struct scan_segment *s, uint16_t from);
void scan_clear_changed(struct scan_segment *s, uint16_t item);

#endif
