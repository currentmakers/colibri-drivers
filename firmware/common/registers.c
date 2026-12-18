/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 */
#include "registers.h"

#include <string.h>
#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/logging/log.h>

#include "coprocessor/coprocessor.h"

LOG_MODULE_REGISTER(registers, LOG_LEVEL_INF);

static const struct device *const slot_i2c = DEVICE_DT_GET(DT_NODELABEL(slot_i2c));

static uint8_t live[REGISTERS_SIZE];
static uint8_t snapshot[REGISTERS_SIZE];

/* I2C target state, touched only from the I2C ISR. */
static uint8_t pointer;
static bool expect_pointer;
static struct registers_write incoming;

K_MSGQ_DEFINE(writes, sizeof(struct registers_write), 4, 1);

void registers_set(uint8_t reg, const void *data, size_t length)
{
	if ((size_t)reg + length > REGISTERS_SIZE) {
		return;
	}
	unsigned int key = irq_lock();
	memcpy(&live[reg], data, length);
	irq_unlock(key);
}

void registers_get(uint8_t reg, void *data, size_t length)
{
	if ((size_t)reg + length > REGISTERS_SIZE) {
		return;
	}
	unsigned int key = irq_lock();
	memcpy(data, &live[reg], length);
	irq_unlock(key);
}

static int on_write_requested(struct i2c_target_config *config)
{
	ARG_UNUSED(config);
	expect_pointer = true;
	incoming.length = 0;
	return 0;
}

static int on_write_received(struct i2c_target_config *config, uint8_t value)
{
	ARG_UNUSED(config);
	if (expect_pointer) {
		pointer = value;
		incoming.reg = value;
		expect_pointer = false;
		return 0;
	}
	if (incoming.length >= REGISTERS_WRITE_MAX) {
		return -ENOMEM; /* NACK: longer writes are not supported */
	}
	incoming.data[incoming.length++] = value;
	pointer++;
	return 0;
}

static int on_read_requested(struct i2c_target_config *config, uint8_t *value)
{
	ARG_UNUSED(config);
	/* Already in the ISR: the live registers cannot change under us. */
	memcpy(snapshot, live, sizeof(snapshot));
	*value = snapshot[pointer++];
	return 0;
}

static int on_read_processed(struct i2c_target_config *config, uint8_t *value)
{
	ARG_UNUSED(config);
	*value = snapshot[pointer++];
	return 0;
}

static int on_stop(struct i2c_target_config *config)
{
	ARG_UNUSED(config);
	if (incoming.length > 0) {
		if (k_msgq_put(&writes, &incoming, K_NO_WAIT) != 0) {
			/* The main loop is behind: drop it, the host repeats. */
		}
		incoming.length = 0;
	}
	expect_pointer = false;
	return 0;
}

static const struct i2c_target_callbacks callbacks = {
	.write_requested = on_write_requested,
	.write_received = on_write_received,
	.read_requested = on_read_requested,
	.read_processed = on_read_processed,
	.stop = on_stop,
};

static struct i2c_target_config target = {
	.address = COPROCESSOR_I2C_ADDRESS,
	.callbacks = &callbacks,
};

int registers_init(uint16_t model_id, uint16_t firmware_version)
{
	registers_set_u8(COPROCESSOR_REG_PROTOCOL, COPROCESSOR_PROTOCOL_VERSION);
	registers_set(COPROCESSOR_REG_MODEL, &model_id, 2);
	registers_set(COPROCESSOR_REG_FIRMWARE, &firmware_version, 2);
	uint16_t status = COPROCESSOR_STATUS_RUNNING;
	registers_set(COPROCESSOR_REG_STATUS, &status, 2);

	if (!device_is_ready(slot_i2c)) {
		LOG_ERR("slot I2C not ready");
		return -ENODEV;
	}
	int ret = i2c_target_register(slot_i2c, &target);
	if (ret < 0) {
		LOG_ERR("i2c_target_register: %d", ret);
	}
	return ret;
}

int registers_next_write(struct registers_write *w, k_timeout_t timeout)
{
	return k_msgq_get(&writes, w, timeout);
}

void registers_tick(void)
{
	registers_set_u32(COPROCESSOR_REG_UPTIME, k_uptime_get_32());
}
