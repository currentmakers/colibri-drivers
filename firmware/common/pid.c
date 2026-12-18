/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * See pid.h. Each function names its counterpart in hakkas'
 * src/blocktypes/process.c.
 */
#include "pid.h"

#include <math.h>

struct limits {
	double lo, hi;
};

/* pid_read(): the limits. */
static struct limits limits_of(const struct pid_inputs *in)
{
	double lo = isnan(in->min) ? -HUGE_VAL : in->min;
	double hi = isnan(in->max) ? HUGE_VAL : in->max;
	if (lo == hi) {
		lo = -HUGE_VAL;
		hi = HUGE_VAL;
	}
	return (struct limits){fmin(lo, hi), fmax(lo, hi)};
}

/* pid_valid() */
static bool valid(const struct pid_inputs *in)
{
	return isfinite(in->setpoint) && isfinite(in->input) && isfinite(in->kp) &&
	       isfinite(in->ki) && isfinite(in->kd);
}

/* pid_error() */
static double error(const struct pid_inputs *in)
{
	return in->reverse ? in->input - in->setpoint : in->setpoint - in->input;
}

/* pid_set() with pid_clamp() */
static void set(struct pid *pid, struct limits l, double u)
{
	u = fmin(fmax(u, l.lo), l.hi);
	pid->output = u;
	pid->saturated = u <= l.lo || u >= l.hi;
}

/* pid_manual() */
static void manual(struct pid *pid, const struct pid_inputs *in)
{
	if (isfinite(in->manual)) {
		set(pid, limits_of(in), in->manual);
	}
}

/* pid_auto() */
static void automatic(struct pid *pid, const struct pid_inputs *in)
{
	if (!valid(in)) {
		return;
	}
	double u = in->kp * error(in) + pid->integral + pid->dterm;
	if (isfinite(u)) {
		set(pid, limits_of(in), u);
	}
}

/* pid_preset() */
static void preset(struct pid *pid, const struct pid_inputs *in)
{
	double i = pid->output - in->kp * error(in) - pid->dterm;
	pid->integral = in->ki != 0.0 && valid(in) && isfinite(i) ? i : 0.0;
}

/* pid_derivative() */
static void derivative(struct pid *pid, const struct pid_inputs *in, double dt)
{
	if (!isfinite(in->input) || !isfinite(in->kd)) {
		pid->have_pv = false;
		pid->dterm = 0.0;
		return;
	}
	if (in->kd == 0.0 || !pid->have_pv) {
		pid->dterm = 0.0;
	} else {
		double dy = in->reverse ? in->input - pid->pv_prev : pid->pv_prev - in->input;
		double tf = in->max_dgain > 0.0 ? fabs(in->kd) / in->max_dgain : 0.0;
		double d = (tf * pid->dterm + in->kd * dy) / (tf + dt);
		pid->dterm = isfinite(d) ? d : 0.0;
	}
	pid->pv_prev = in->input;
	pid->have_pv = true;
}

/* pid_step() */
static void step(struct pid *pid, const struct pid_inputs *in, double dt)
{
	if (!valid(in)) {
		pid->have_pv = false;
		pid->dterm = 0.0;
		return;
	}
	derivative(pid, in, dt);
	struct limits l = limits_of(in);
	double e = error(in);
	double pterm = in->kp * e;
	double integral = 0.0;
	if (in->ki != 0.0) {
		double u0 = pterm + pid->integral + pid->dterm;
		double inc = in->ki * e * dt;
		if (inc > 0.0) {
			inc = fmin(inc, fmax(0.0, l.hi - u0));
		} else if (inc < 0.0) {
			inc = fmax(inc, fmin(0.0, l.lo - u0));
		}
		integral = pid->integral + inc;
	}
	double u = pterm + integral + pid->dterm;
	if (!isfinite(u)) {
		return;
	}
	pid->integral = integral;
	set(pid, l, u);
}

/* pid(), REASON_START */
void pid_start(struct pid *pid, const struct pid_inputs *in)
{
	*pid = (struct pid){.automatic = in->automatic};
	if (in->automatic) {
		automatic(pid, in);
	} else {
		manual(pid, in);
		preset(pid, in);
	}
}

/* pid(), REASON_TIMER */
void pid_sample(struct pid *pid, const struct pid_inputs *in, double dt_s)
{
	if (!(dt_s > 0.0)) {
		if (in->automatic) {
			automatic(pid, in);
		} else {
			manual(pid, in);
		}
	} else if (in->automatic) {
		step(pid, in, dt_s);
	} else {
		derivative(pid, in, dt_s);
		manual(pid, in);
	}
	pid->automatic = in->automatic;
}

/* pid(), REASON_INPUT */
void pid_input(struct pid *pid, const struct pid_inputs *in)
{
	if (in->ki == 0.0) {
		pid->integral = 0.0;
	}
	if (in->kd == 0.0) {
		pid->dterm = 0.0;
	}
	if (in->automatic) {
		if (!pid->automatic) {
			preset(pid, in); /* manual -> auto: bumpless */
		}
		automatic(pid, in);
	} else {
		manual(pid, in);
	}
	pid->automatic = in->automatic;
}
