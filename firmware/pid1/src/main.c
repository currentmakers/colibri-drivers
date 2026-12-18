/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * Co-processor firmware for Colibri PID1: a PID regulator from the Pt1000
 * input to the 0-10 V output, with its settings and measurements in the
 * register file on the slot I2C (include/coprocessor/pid1.h).
 */
#include <math.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include "coprocessor/pid1.h"
#include "dac.h"
#include "pid.h"
#include "registers.h"
#include "rtd.h"
#include "watchdog.h"

LOG_MODULE_REGISTER(pid1, LOG_LEVEL_INF);

#define MODEL_ID 9
#define FIRMWARE_VERSION 0x0100 /* 1.0 */
#define LOOP_MS 5

struct settings {
	float setpoint, kp, ki, kd, max_dgain, min, max, manual, sample_ms;
	bool reverse, automatic;
};

struct calibration {
	float dac_gain, rtd_gain, rtd_offset;
};

static bool writable(uint8_t reg, size_t length)
{
	size_t end = (size_t)reg + length;
	return (reg >= PID1_REG_SETPOINT && end <= PID1_REG_AUTO + 1) ||
	       (reg >= PID1_REG_DAC_GAIN && end <= PID1_REG_RTD_OFFSET + 4);
}

static float get_f32(uint8_t reg)
{
	float v;
	registers_get(reg, &v, 4);
	return v;
}

static uint8_t get_u8(uint8_t reg)
{
	uint8_t v;
	registers_get(reg, &v, 1);
	return v;
}

static float finite_or(float v, float fallback)
{
	return isfinite(v) ? v : fallback;
}

static void read_settings(struct settings *s)
{
	s->setpoint = finite_or(get_f32(PID1_REG_SETPOINT), 0.0f);
	s->kp = finite_or(get_f32(PID1_REG_KP), 0.0f);
	s->ki = finite_or(get_f32(PID1_REG_KI), 0.0f);
	s->kd = finite_or(get_f32(PID1_REG_KD), 0.0f);
	s->max_dgain = finite_or(get_f32(PID1_REG_MAX_DGAIN), 0.0f);
	s->min = finite_or(get_f32(PID1_REG_MIN), 0.0f);
	s->max = finite_or(get_f32(PID1_REG_MAX), 0.0f);
	s->manual = finite_or(get_f32(PID1_REG_MANUAL), 0.0f);
	s->sample_ms = finite_or(get_f32(PID1_REG_SAMPLE_MS), 0.0f);
	s->reverse = get_u8(PID1_REG_REVERSE) != 0;
	s->automatic = get_u8(PID1_REG_AUTO) != 0;
}

static float plausible(float v, float nominal, float lo, float hi)
{
	return isfinite(v) && v >= lo && v <= hi ? v : nominal;
}

static void read_calibration(struct calibration *c)
{
	const float n = PID1_NOMINAL_DAC_GAIN;
	c->dac_gain = plausible(get_f32(PID1_REG_DAC_GAIN), n, 0.8f * n, 1.2f * n);
	c->rtd_gain = plausible(get_f32(PID1_REG_RTD_GAIN), 1.0f, 0.9f, 1.1f);
	c->rtd_offset = plausible(get_f32(PID1_REG_RTD_OFFSET), 0.0f, -50.0f, 50.0f);
}

/* The regulator's inputs, as hakkas' process/PID's. One deliberate
 * difference: no limits (equal) means the DAC's range here, and limits are
 * kept inside it, so that conditional integration and `saturated` see the
 * real end of the output. */
static void pid_inputs_from(struct pid_inputs *p, const struct settings *s, float temperature)
{
	float lo = fminf(s->min, s->max), hi = fmaxf(s->min, s->max);
	if (lo == hi) {
		lo = 0.0f;
		hi = PID1_FULL_SCALE_V;
	}
	lo = fminf(fmaxf(lo, 0.0f), PID1_FULL_SCALE_V);
	hi = fminf(fmaxf(hi, 0.0f), PID1_FULL_SCALE_V);
	if (lo == hi) { /* both outside on the same side */
		lo = 0.0f;
		hi = PID1_FULL_SCALE_V;
	}
	*p = (struct pid_inputs){.setpoint = s->setpoint, .input = temperature, .kp = s->kp,
				 .ki = s->ki, .kd = s->kd, .max_dgain = s->max_dgain, .min = lo,
				 .max = hi, .manual = s->manual, .reverse = s->reverse,
				 .automatic = s->automatic};
}

/* hakkas' pid_period(): whole milliseconds, at least 1; 0 = no sampling. */
static uint32_t period_ms(float ms)
{
	if (!(ms > 0.0f) || !isfinite(ms)) {
		return 0;
	}
	return ms < 1.0f ? 1 : (ms > 4.0e9f ? 4000000000u : (uint32_t)(ms + 0.5f));
}

int main(void)
{
	struct settings settings;
	struct calibration calibration;
	struct pid_inputs inputs;
	struct pid pid;
	struct rtd_reading rtd = {.fault = true};
	float temperature = NAN; /* NaN while there is no valid measurement */
	uint32_t period = 0;
	int64_t last_sample = 0;

	/* Rest state: manual, 0 V, no sampling; nominal calibration. */
	registers_set_f32(PID1_REG_DAC_GAIN, PID1_NOMINAL_DAC_GAIN);
	registers_set_f32(PID1_REG_RTD_GAIN, 1.0f);
	read_settings(&settings);
	read_calibration(&calibration);
	pid_inputs_from(&inputs, &settings, temperature);
	pid_start(&pid, &inputs);

	dac_init();
	dac_set(0.0f, calibration.dac_gain);
	rtd_init();
	registers_init(MODEL_ID, FIRMWARE_VERSION);
	watchdog_start(1000);
	LOG_INF("Colibri PID1 co-processor");

	while (true) {
		struct registers_write w;
		bool changed = false;
		while (registers_next_write(&w, changed ? K_NO_WAIT : K_MSEC(LOOP_MS)) == 0) {
			if (writable(w.reg, w.length)) {
				registers_set(w.reg, w.data, w.length);
				changed = true;
			}
		}
		if (changed) {
			read_settings(&settings);
			read_calibration(&calibration);
		}

		rtd_poll(&rtd, calibration.rtd_gain, calibration.rtd_offset);
		if (rtd.fresh) {
			float t = rtd.fault ? NAN : rtd.temperature;
			if (!(t == temperature) && !(isnan(t) && isnan(temperature))) {
				temperature = t;
				changed = true;
			}
		}

		int64_t now = k_uptime_get();
		if (changed) {
			/* An input changed: hakkas' REASON_INPUT. */
			pid_inputs_from(&inputs, &settings, temperature);
			pid_input(&pid, &inputs);
			uint32_t p = period_ms(settings.sample_ms);
			if (p != period && period == 0) {
				last_sample = now; /* leaving "no sampling": dt from now */
			}
			period = p;
		}
		if (period > 0 && now - last_sample >= period) {
			/* hakkas' REASON_TIMER, dt = the time since the last sample. */
			pid_sample(&pid, &inputs, (double)(now - last_sample) / 1000.0);
			last_sample = now;
		}

		float volts = dac_set((float)pid.output, calibration.dac_gain);
		uint8_t flags = (pid.saturated ? PID1_FLAG_SATURATED : 0) |
				(rtd.fault ? PID1_FLAG_FAULT : 0) |
				(pid.automatic ? PID1_FLAG_AUTO : 0);
		registers_set_f32(PID1_REG_TEMPERATURE, temperature);
		registers_set_f32(PID1_REG_OUTPUT, volts);
		registers_set_u8(PID1_REG_FLAGS, flags);
		registers_set_u8(PID1_REG_RTD_FAULT, rtd.fault_status);
		registers_set_f32(PID1_REG_RESISTANCE, rtd.fault ? NAN : rtd.resistance);
		registers_tick();
		watchdog_feed();
	}
	return 0;
}
