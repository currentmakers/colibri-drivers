/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 */
#include "segment.h"

#include <string.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/modbus/modbus.h>

#define STACK_SIZE 1024
#define PRIORITY 5
#define IDLE_MS 20

struct segment segments[2] = {
	{.name = "modbus0"},
	{.name = "modbus1"},
};

/* The Modbus interface is used only by its segment's thread, and
 * reconfigured under the same mutex. */
static struct k_mutex bus[2];

int segment_configure(struct segment *seg, const struct proto_serial *serial)
{
	size_t n = (size_t)(seg - segments);
	struct modbus_iface_param param = {
		.mode = MODBUS_MODE_RTU,
		.rx_timeout = (uint32_t)serial->timeout_ms * 1000u,
		.serial = {
			.baud = serial->baud,
			.parity = (enum uart_config_parity)serial->parity,
			.stop_bits = serial->stop_bits == 2 ? UART_CFG_STOP_BITS_2
							     : UART_CFG_STOP_BITS_1,
		},
	};
	if (seg->iface < 0) {
		return -ENODEV;
	}
	k_mutex_lock(&bus[n], K_FOREVER);
	if (seg->ready) {
		modbus_disable((uint8_t)seg->iface);
	}
	int ret = modbus_init_client(seg->iface, param);
	seg->ready = ret == 0;
	if (seg->ready) {
		seg->serial = *serial;
	}
	k_mutex_unlock(&bus[n]);
	return ret;
}

static void unpack_bits(const uint8_t *bytes, uint16_t *words, uint8_t count)
{
	for (uint8_t i = 0; i < count; i++) {
		words[i] = (bytes[i / 8] >> (i % 8)) & 1u;
	}
}

static void pack_bits(const uint16_t *words, uint8_t *bytes, uint8_t count)
{
	memset(bytes, 0, (count + 7) / 8);
	for (uint8_t i = 0; i < count; i++) {
		if (words[i]) {
			bytes[i / 8] |= (uint8_t)(1u << (i % 8));
		}
	}
}

/* One transaction. The Modbus client returns 0, a positive exception code,
 * or a negative errno (timeout, CRC, framing). */
static int transact(int iface, const struct scan_action *a, uint16_t *data)
{
	uint8_t bits[(SCAN_MAX_COUNT + 7) / 8];
	uint16_t regs[SCAN_MAX_COUNT];
	int ret;

	if (a->kind == SCAN_READ) {
		switch (a->table) {
		case SCAN_COIL:
			ret = modbus_read_coils(iface, a->unit, a->address, bits, a->count);
			if (ret == 0) {
				unpack_bits(bits, data, a->count);
			}
			return ret;
		case SCAN_DISCRETE:
			ret = modbus_read_dinputs(iface, a->unit, a->address, bits, a->count);
			if (ret == 0) {
				unpack_bits(bits, data, a->count);
			}
			return ret;
		case SCAN_INPUT:
			return modbus_read_input_regs(iface, a->unit, a->address, data, a->count);
		default:
			return modbus_read_holding_regs(iface, a->unit, a->address, data, a->count);
		}
	}
	/* Writes: single-item function codes for one, multiple otherwise. */
	if (a->table == SCAN_COIL) {
		if (a->count == 1) {
			return modbus_write_coil(iface, a->unit, a->address, a->data[0] != 0);
		}
		pack_bits(a->data, bits, a->count);
		return modbus_write_coils(iface, a->unit, a->address, bits, a->count);
	}
	if (a->count == 1) {
		return modbus_write_holding_reg(iface, a->unit, a->address, a->data[0]);
	}
	memcpy(regs, a->data, a->count * sizeof(uint16_t));
	return modbus_write_holding_regs(iface, a->unit, a->address, regs, a->count);
}

static void run(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);
	struct segment *seg = p1;
	size_t n = (size_t)(seg - segments);
	struct scan_action a;
	uint16_t data[SCAN_MAX_COUNT];

	while (true) {
		seg->heartbeat_ms = k_uptime_get_32();
		if (!seg->ready) {
			k_sleep(K_MSEC(IDLE_MS));
			continue;
		}
		k_mutex_lock(&seg->lock, K_FOREVER);
		scan_next(&seg->scan, k_uptime_get_32(), &a);
		k_mutex_unlock(&seg->lock);
		if (a.kind == SCAN_IDLE) {
			k_sleep(K_MSEC(IDLE_MS));
			continue;
		}

		k_mutex_lock(&bus[n], K_FOREVER);
		int ret = transact(seg->iface, &a, data);
		k_mutex_unlock(&bus[n]);

		enum scan_result result = ret == 0 ? SCAN_OK : ret > 0 ? SCAN_EXCEPTION : SCAN_FAILED;
		k_mutex_lock(&seg->lock, K_FOREVER);
		scan_done(&seg->scan, &a, result, ret > 0 ? (uint8_t)ret : 0, data,
			  k_uptime_get_32());
		k_mutex_unlock(&seg->lock);
	}
}

K_THREAD_STACK_ARRAY_DEFINE(stacks, 2, STACK_SIZE);
static struct k_thread threads[2];

void segments_start(void)
{
	for (size_t i = 0; i < 2; i++) {
		struct segment *seg = &segments[i];
		k_mutex_init(&bus[i]);
		seg->iface = modbus_iface_get_by_name(seg->name);
		seg->heartbeat_ms = k_uptime_get_32();
		k_thread_create(&threads[i], stacks[i], STACK_SIZE, run, seg, NULL, NULL, PRIORITY,
				0, K_NO_WAIT);
	}
}
