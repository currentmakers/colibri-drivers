/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * The co-processor's register file on the slot I2C (include/coprocessor/
 * coprocessor.h). The application keeps the live registers current with
 * registers_set(); the I2C target serves reads from a snapshot taken at the
 * start of each read, and hands completed writes to registers_next_write().
 */
#ifndef FIRMWARE_REGISTERS_H
#define FIRMWARE_REGISTERS_H

#include <stdint.h>
#include <stddef.h>
#include <zephyr/kernel.h>

#define REGISTERS_SIZE 256
#define REGISTERS_WRITE_MAX 32

struct registers_write {
	uint8_t reg;
	uint8_t length;
	uint8_t data[REGISTERS_WRITE_MAX];
};

/* Starts the I2C target and fills the common registers. */
int registers_init(uint16_t model_id, uint16_t firmware_version);

/* Copies into the live registers (atomic with respect to the I2C reads). */
void registers_set(uint8_t reg, const void *data, size_t length);
void registers_get(uint8_t reg, void *data, size_t length);

static inline void registers_set_u8(uint8_t reg, uint8_t v)
{
	registers_set(reg, &v, 1);
}
static inline void registers_set_u32(uint8_t reg, uint32_t v)
{
	registers_set(reg, &v, 4);
}
static inline void registers_set_f32(uint8_t reg, float v)
{
	registers_set(reg, &v, 4);
}

/* The next completed host write, waiting up to timeout. 0 or -EAGAIN. */
int registers_next_write(struct registers_write *w, k_timeout_t timeout);

/* Refreshes the uptime register; call from the main loop. */
void registers_tick(void);

#endif
