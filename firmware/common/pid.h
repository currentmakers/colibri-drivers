/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * The PID regulator of hakkas' process/PID (hakkas/specifications/
 * 03-block-types.md §6.1, hakkas/src/blocktypes/process.c), ported for the
 * STM32C071 co-processors. The two must behave the same: a change to one is
 * made to the other (decided 2026-12-18). It computes in double, as hakkas
 * does: in single precision, conditional integration lands a few µV off a
 * limit and `saturated` differs (soft-float double costs a few µs per sample
 * on the M0+, negligible at the regulator's rates).
 *
 *   - parallel form: out = Kp·e + I + D, e = setpoint − input (reverse:
 *     input − setpoint);
 *   - the integral kept as a term, advanced by Ki·e·dt with conditional
 *     integration: it never drives the output further beyond a limit;
 *   - the derivative on the measurement, filtered so that its gain is at
 *     most max_dgain (Tf = |Kd| / max_dgain, backward Euler);
 *   - equal limits are no limits; a NaN limit is none on its side;
 *   - manual -> automatic presets the integral so the output continues;
 *   - non-finite inputs hold the output.
 *
 * The block's engine events map to: pid_start() (START), pid_sample()
 * (TIMER, every sample_ms, dt = the time since the last sample) and
 * pid_input() (INPUT: any input changed, including the measurement).
 */
#ifndef FIRMWARE_PID_H
#define FIRMWARE_PID_H

#include <stdbool.h>

struct pid_inputs {
	double setpoint;
	double input;     /* the measurement; NaN while there is none */
	double kp;        /* proportional gain */
	double ki;        /* integral gain, 1/s */
	double kd;        /* derivative gain, s */
	double max_dgain; /* <= 0 or NaN: no limit */
	double min, max;  /* output limits; equal: none */
	double manual;    /* the output in manual */
	bool reverse;
	bool automatic;
};

struct pid {
	double integral; /* Ki·∫e dt, in output units */
	double dterm;    /* the derivative term of the last sample */
	double pv_prev;  /* the measurement at the last sample */
	bool have_pv;
	bool automatic; /* the mode at the last call */
	double output;
	bool saturated;
};

void pid_start(struct pid *pid, const struct pid_inputs *in);
void pid_sample(struct pid *pid, const struct pid_inputs *in, double dt_s);
void pid_input(struct pid *pid, const struct pid_inputs *in);

#endif
