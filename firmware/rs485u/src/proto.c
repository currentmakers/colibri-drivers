/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * See proto.h and include/coprocessor/rs485u.h.
 */
#include "proto.h"

#include <string.h>

#include "coprocessor/rs485u.h"

static uint16_t u16(const uint8_t *p)
{
	return (uint16_t)(p[0] | p[1] << 8);
}

static uint32_t u32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v)
{
	put16(p, (uint16_t)v);
	put16(p + 2, (uint16_t)(v >> 16));
}

static void words(uint16_t *out, const uint8_t *in, uint8_t count)
{
	for (uint8_t i = 0; i < count; i++) {
		out[i] = u16(&in[2 * i]);
	}
}

/* The response's data: its builder. */
struct out {
	uint8_t *data;
	size_t length;
};

static int index_result(struct out *o, int index, bool wide)
{
	if (index < 0) {
		return RS485U_E_ARGUMENT;
	}
	if (wide) {
		put16(o->data, (uint16_t)index);
		o->length = 2;
	} else {
		o->data[0] = (uint8_t)index;
		o->length = 1;
	}
	return RS485U_OK;
}

static size_t record(const struct scan_segment *s, uint16_t item, uint8_t *p)
{
	const struct scan_item *it = &s->items[item];
	put16(p, item);
	p[2] = it->count;
	p[3] = it->exception;
	for (uint8_t i = 0; i < it->count; i++) {
		put16(&p[4 + 2 * i], s->values[it->value + i]);
	}
	return 4u + 2u * it->count;
}

static int changes(struct scan_segment *s, struct out *o)
{
	uint32_t online = 0;
	for (uint8_t d = 0; d < s->device_count; d++) {
		if (s->devices[d].online) {
			online |= 1u << d;
		}
	}
	put32(o->data, online);
	size_t at = 6;
	uint8_t records = 0;
	uint8_t more = 0;
	for (int i = scan_next_changed(s, 0); i >= 0; i = scan_next_changed(s, (uint16_t)(i + 1))) {
		size_t size = 4u + 2u * s->items[i].count;
		if (at + size > RS485U_RESPONSE_MAX) {
			more = 1; /* the rest next time */
			break;
		}
		at += record(s, (uint16_t)i, &o->data[at]);
		scan_clear_changed(s, (uint16_t)i);
		records++;
	}
	o->data[4] = records;
	o->data[5] = more;
	o->length = at;
	return RS485U_OK;
}

static bool serial_valid(const struct proto_serial *p)
{
	return p->baud >= 1200 && p->baud <= 115200 && p->parity <= 2 &&
	       (p->stop_bits == 1 || p->stop_bits == 2) && p->timeout_ms >= 10 &&
	       p->timeout_ms <= 2000;
}

/* A command for segment s; a = its arguments, n = their length. */
static int command(struct scan_segment *s, int segment, const struct proto_ops *ops, uint8_t cmd,
		   const uint8_t *a, size_t n, struct out *o)
{
	uint16_t data[RS485U_WRITE_MAX_WORDS];
	switch (cmd) {
	case RS485U_CLEAR:
		scan_init(s);
		return RS485U_OK;
	case RS485U_SERIAL: {
		if (n < 11) {
			return RS485U_E_ARGUMENT;
		}
		struct proto_serial p = {.baud = u32(a), .parity = a[4], .stop_bits = a[5],
					 .timeout_ms = u16(&a[6])};
		uint16_t probe_s = u16(&a[9]);
		if (!serial_valid(&p) || a[8] > 3 || probe_s < 1) {
			return RS485U_E_ARGUMENT;
		}
		/* The line is set up without the lock: the segment thread
		 * holds it only between transactions. */
		ops->unlock(segment);
		int ret = ops->serial(segment, &p);
		ops->lock(segment);
		if (ret < 0) {
			return RS485U_E_SERIAL;
		}
		s->retries = a[8];
		s->probe_interval_ms = probe_s * 1000u;
		return RS485U_OK;
	}
	case RS485U_DEVICE:
		if (n < 3) {
			return RS485U_E_ARGUMENT;
		}
		return index_result(o, scan_add_device(s, a[0], u16(&a[1]) * 60000u), false);
	case RS485U_ITEM:
		if (n < 6) {
			return RS485U_E_ARGUMENT;
		}
		return index_result(o, scan_add_item(s, a[0], (enum scan_table)a[1], u16(&a[4]),
						     a[3], (enum scan_group)a[2]),
				    true);
	case RS485U_POWER_UP:
	case RS485U_WRITE: {
		if (n < 5 || a[2] < 1 || a[2] > RS485U_WRITE_MAX_WORDS || n < 5u + 2u * a[2]) {
			return RS485U_E_ARGUMENT;
		}
		words(data, &a[5], a[2]);
		if (cmd == RS485U_POWER_UP) {
			return index_result(o, scan_add_power_up(s, a[0], (enum scan_table)a[1],
								 u16(&a[3]), a[2], data),
					    true);
		}
		int ret = scan_write(s, a[0], (enum scan_table)a[1], u16(&a[3]), a[2], data);
		return ret == -2 ? RS485U_E_BUSY : ret < 0 ? RS485U_E_ARGUMENT : RS485U_OK;
	}
	case RS485U_START:
		scan_start(s, ops->now_ms());
		return RS485U_OK;
	case RS485U_READ: {
		if (n < 2 || u16(a) >= s->item_count) {
			return RS485U_E_ARGUMENT;
		}
		const struct scan_item *it = &s->items[u16(a)];
		o->data[0] = it->count;
		o->data[1] = it->exception;
		o->data[2] = it->read ? 1 : 0;
		o->data[3] = 0;
		for (uint8_t i = 0; i < it->count; i++) {
			put16(&o->data[4 + 2 * i], s->values[it->value + i]);
		}
		o->length = 4u + 2u * it->count;
		return RS485U_OK;
	}
	case RS485U_CHANGES:
		return changes(s, o);
	default:
		return RS485U_E_COMMAND;
	}
}

size_t proto_handle(struct scan_segment *segments[PROTO_SEGMENTS], const struct proto_ops *ops,
		    const uint8_t *cmd, size_t length, uint8_t *response)
{
	struct out o = {.data = &response[RS485U_RESPONSE_HEADER], .length = 0};
	int status;
	if (length < 3) {
		status = RS485U_E_ARGUMENT;
	} else if (cmd[2] >= PROTO_SEGMENTS) {
		status = RS485U_E_SEGMENT;
	} else {
		int segment = cmd[2];
		ops->lock(segment);
		status = command(segments[segment], segment, ops, cmd[1], &cmd[3], length - 3, &o);
		ops->unlock(segment);
	}
	if (status != RS485U_OK) {
		o.length = 0;
	}
	response[0] = length > 0 ? cmd[0] : 0;
	response[1] = (uint8_t)(int8_t)status;
	response[2] = (uint8_t)o.length;
	response[3] = length > 1 ? cmd[1] : 0;
	return RS485U_RESPONSE_HEADER + o.length;
}
