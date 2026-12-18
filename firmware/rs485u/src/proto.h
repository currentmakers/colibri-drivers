/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * The RS485U's command protocol (include/coprocessor/rs485u.h): decodes a
 * command from the MCU module, applies it to the segments' schedulers and
 * builds the response. Portable C; the co-processor supplies the locking and
 * the serial-line set-up through proto_ops (main.c), tests/test_proto.c its
 * own.
 */
#ifndef RS485U_PROTO_H
#define RS485U_PROTO_H

#include <stddef.h>
#include <stdint.h>

#include "scan.h"

#define PROTO_SEGMENTS 2

struct proto_serial {
	uint32_t baud;
	uint8_t parity;    /* 0 none, 1 odd, 2 even */
	uint8_t stop_bits; /* 1 or 2 */
	uint16_t timeout_ms;
};

struct proto_ops {
	void (*lock)(int segment);
	void (*unlock)(int segment);
	int (*serial)(int segment, const struct proto_serial *serial); /* 0 or negative */
	uint32_t (*now_ms)(void);
};

/* Handles one command (length bytes, as written by the host) and writes the
 * response, header included, to response (at least RS485U_RESPONSE_HEADER +
 * RS485U_RESPONSE_MAX bytes). Returns the response's length. */
size_t proto_handle(struct scan_segment *segments[PROTO_SEGMENTS], const struct proto_ops *ops,
		    const uint8_t *command, size_t length, uint8_t *response);

#endif
