/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * One RS-485 segment of the RS485U: a Modbus RTU client interface and the
 * thread that runs the scheduler (scan.h) on it.
 */
#ifndef RS485U_SEGMENT_H
#define RS485U_SEGMENT_H

#include <stdint.h>
#include <zephyr/kernel.h>

#include "proto.h"
#include "scan.h"

struct segment {
	const char *name;   /* the Modbus interface, from the devicetree */
	int iface;
	struct proto_serial serial;
	struct scan_segment scan;
	struct k_mutex lock;      /* scan state: the thread and the host side */
	uint32_t heartbeat_ms;    /* the thread's last pass, for the watchdog */
	bool ready;
};

extern struct segment segments[2];

/* Sets the serial line (re-initialises the Modbus interface). */
int segment_configure(struct segment *seg, const struct proto_serial *serial);

/* Starts both segment threads, after the scan tables are filled. */
void segments_start(void);

#endif
