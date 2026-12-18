/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * Co-processor firmware for Colibri DII and DIU: per input the state, a pulse
 * count, the frequency and the duty cycle, served to the host on the slot I2C
 * (include/coprocessor/digital-inputs.h).
 */
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/logging/log.h>

#include "registers.h"
#include "watchdog.h"
#include "coprocessor/digital-inputs.h"

LOG_MODULE_REGISTER(digital_inputs, LOG_LEVEL_INF);

#define USER_NODE DT_PATH(zephyr_user)
#define INPUTS DT_PROP_LEN(USER_NODE, input_gpios)
BUILD_ASSERT(INPUTS >= 1 && INPUTS <= DI_MAX_INPUTS);

#if DT_HAS_COMPAT_STATUS_OKAY(currentmakers_colibri_diu) || defined(CONFIG_BOARD_COLIBRI_DIU)
#define MODEL_ID 6
#else
#define MODEL_ID 4
#endif
#define FIRMWARE_VERSION 0x0100 /* 1.0 */
#define LOOP_MS 10

#define SPEC(node, prop, idx) GPIO_DT_SPEC_GET_BY_IDX(node, prop, idx),
static const struct gpio_dt_spec pins[INPUTS] = {
	DT_FOREACH_PROP_ELEM(USER_NODE, input_gpios, SPEC)
};

/* Written by the edge interrupt, read by the main loop with interrupts off. */
struct input {
	struct gpio_callback callback;
	bool active;
	bool have_start;   /* last_start is valid */
	bool have_period;  /* period/high are valid */
	uint32_t count;
	uint32_t last_start; /* cycle count of the last activation */
	uint32_t last_end;   /* cycle count of the last deactivation */
	uint32_t period;     /* cycles between the last two activations */
	uint32_t high;       /* active cycles within that period */
};

static struct input inputs[INPUTS];

static void on_edge(const struct device *port, struct gpio_callback *cb, gpio_port_pins_t pins_hit)
{
	ARG_UNUSED(port);
	ARG_UNUSED(pins_hit);
	uint32_t now = k_cycle_get_32();
	struct input *in = CONTAINER_OF(cb, struct input, callback);
	size_t i = in - inputs;
	bool active = gpio_pin_get_dt(&pins[i]) > 0;

	if (active == in->active) {
		return; /* a glitch shorter than the interrupt latency */
	}
	in->active = active;
	if (active) {
		if (in->have_start) {
			in->period = now - in->last_start;
			in->high = in->last_end - in->last_start;
			in->have_period = true;
		}
		in->last_start = now;
		in->have_start = true;
		in->count++;
	} else {
		in->last_end = now;
	}
}

static void publish(size_t i, uint32_t now, uint32_t cycles_per_s, uint8_t *states)
{
	unsigned int key = irq_lock();
	struct input in = inputs[i];
	irq_unlock(key);

	float frequency = 0.0f;
	float duty = in.active ? 100.0f : 0.0f;
	uint32_t idle_cycles = (uint32_t)((uint64_t)DI_IDLE_MS * cycles_per_s / 1000U);
	uint32_t since = now - in.last_start;

	if (in.have_period && in.period > 0 && in.have_start && since < idle_cycles) {
		uint32_t period = in.period;
		if (since > period) {
			/* No activation for longer than the last period: the
			 * frequency is at most 1 / (time since the last one). */
			period = since;
		} else {
			duty = 100.0f * (float)in.high / (float)in.period;
		}
		frequency = (float)cycles_per_s / (float)period;
	}

	uint8_t base = (uint8_t)DI_REG_INPUT(i);
	registers_set_u8(base + DI_INPUT_STATE, in.active ? 1 : 0);
	registers_set_u32(base + DI_INPUT_COUNT, in.count);
	registers_set_f32(base + DI_INPUT_FREQUENCY, frequency);
	registers_set_f32(base + DI_INPUT_DUTY, duty);
	if (in.active) {
		*states |= (uint8_t)(1U << i);
	}
}

int main(void)
{
	const uint32_t cycles_per_s = sys_clock_hw_cycles_per_sec();

	for (size_t i = 0; i < INPUTS; i++) {
		if (!gpio_is_ready_dt(&pins[i])) {
			LOG_ERR("input %u: GPIO not ready", (unsigned int)i + 1);
			return 0;
		}
		gpio_pin_configure_dt(&pins[i], GPIO_INPUT);
		inputs[i].active = gpio_pin_get_dt(&pins[i]) > 0;
		gpio_init_callback(&inputs[i].callback, on_edge, BIT(pins[i].pin));
		gpio_add_callback_dt(&pins[i], &inputs[i].callback);
		gpio_pin_interrupt_configure_dt(&pins[i], GPIO_INT_EDGE_BOTH);
	}

	registers_init(MODEL_ID, FIRMWARE_VERSION);
	registers_set_u8(DI_REG_COUNT, INPUTS);

	watchdog_start(1000);

	LOG_INF("Colibri %s co-processor, %d inputs", MODEL_ID == 6 ? "DIU" : "DII", INPUTS);

	while (true) {
		uint32_t now = k_cycle_get_32();
		uint8_t states = 0;
		for (size_t i = 0; i < INPUTS; i++) {
			publish(i, now, cycles_per_s, &states);
		}
		registers_set_u8(DI_REG_STATES, states);
		registers_tick();
		watchdog_feed();
		/* No writable registers: just drop host writes. */
		struct registers_write w;
		(void)registers_next_write(&w, K_MSEC(LOOP_MS));
	}
	return 0;
}
