/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * Host test of the PID core (pid.h), the behaviour of hakkas' process/PID
 * (03 §6.1; its own tests are hakkas/tests/test_pid.c):
 *   cc -std=c11 -Wall -Wextra -I.. test_pid.c ../pid.c -lm && ./a.out
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "pid.h"

static int failures;

#define CHECK(cond, ...)                                                                           \
	do {                                                                                       \
		if (!(cond)) {                                                                     \
			printf("FAIL %s:%d: ", __FILE__, __LINE__);                                \
			printf(__VA_ARGS__);                                                       \
			printf("\n");                                                              \
			failures++;                                                                \
		}                                                                                  \
	} while (0)

static bool near(double a, double b)
{
	return fabs(a - b) <= 1e-4 * fmax(1.0, fabs(b));
}

/* hakkas' test setup(): kp 1, max_dgain 10, limits 0-100, automatic. */
static struct pid_inputs configured(void)
{
	return (struct pid_inputs){.kp = 1.0, .max_dgain = 10.0, .min = 0.0, .max = 100.0,
				   .automatic = true};
}

static void resting(void)
{
	struct pid_inputs in = {0};
	struct pid pid;
	pid_start(&pid, &in);
	in.setpoint = 50.0;
	pid_input(&pid, &in);
	pid_sample(&pid, &in, 1.0);
	CHECK(pid.output == 0.0 && !pid.saturated, "at rest: output %g", pid.output);
}

static void proportional_on_input(void)
{
	struct pid_inputs in = configured();
	struct pid pid;
	in.kp = 2.0;
	in.setpoint = 30.0;
	in.input = 20.0;
	pid_start(&pid, &in);
	CHECK(near(pid.output, 20.0), "P at start %g", pid.output);
	in.input = 25.0; /* an input change recomputes P at once */
	pid_input(&pid, &in);
	CHECK(near(pid.output, 10.0), "P on input %g", pid.output);
}

static void integral_per_dt(void)
{
	struct pid_inputs in = configured();
	struct pid pid;
	in.kp = 0.0;
	in.ki = 0.5;
	in.setpoint = 10.0;
	pid_start(&pid, &in);
	pid_sample(&pid, &in, 1.0);
	CHECK(near(pid.output, 5.0), "after 1 s %g", pid.output);
	pid_sample(&pid, &in, 3.0); /* a late tick integrates the time passed */
	CHECK(near(pid.output, 20.0), "after 4 s %g", pid.output);
}

static void conditional_integration(void)
{
	struct pid_inputs in = configured();
	struct pid pid;
	in.ki = 1.0;
	in.setpoint = 50.0;
	pid_start(&pid, &in);
	for (int i = 0; i < 100; i++) {
		pid_sample(&pid, &in, 1.0); /* the plant never responds */
	}
	CHECK(pid.saturated && pid.output == 100.0, "not at the limit: %g", pid.output);
	CHECK(near(pid.integral, 50.0), "integral %g, expected 50 (lands on the limit)",
	      pid.integral);
	in.input = 51.0; /* the error reverses */
	pid_input(&pid, &in);
	pid_sample(&pid, &in, 1.0);
	CHECK(pid.output < 100.0, "stuck at the limit: %g", pid.output);
}

static void derivative_filter(void)
{
	/* A measurement step of 1 within one sample: Kd/(Tf + dt) < max_dgain. */
	struct pid_inputs in = configured();
	struct pid pid;
	in.kp = 0.0;
	in.kd = 4.0;
	in.min = -100.0;
	in.setpoint = 0.0;
	pid_start(&pid, &in);
	pid_sample(&pid, &in, 1.0); /* the first sample only records the measurement */
	CHECK(pid.dterm == 0.0, "first sample kicked: %g", pid.dterm);
	in.input = 1.0;
	pid_input(&pid, &in);
	pid_sample(&pid, &in, 1.0);
	double tf = 4.0 / 10.0;
	CHECK(near(pid.dterm, -4.0 / (tf + 1.0)), "D %g", pid.dterm);
	pid_sample(&pid, &in, 1.0);
	CHECK(near(pid.dterm, -4.0 / (tf + 1.0) * tf / (tf + 1.0)), "D decay %g", pid.dterm);
	in.kd = 0.0; /* Kd = 0 clears D at once */
	pid_input(&pid, &in);
	CHECK(pid.dterm == 0.0, "D not cleared");
}

static void reverse(void)
{
	struct pid_inputs in = configured();
	struct pid pid;
	in.reverse = true;
	in.setpoint = 20.0;
	in.input = 25.0;
	pid_start(&pid, &in);
	CHECK(near(pid.output, 5.0), "reverse P %g", pid.output);
}

static void bumpless(void)
{
	/* Manual 40 with an error of 10 at the switch: the output stays 40. */
	struct pid_inputs in = configured();
	struct pid pid;
	in.ki = 0.1;
	in.automatic = false;
	in.manual = 40.0;
	in.setpoint = 30.0;
	in.input = 20.0;
	pid_start(&pid, &in);
	CHECK(near(pid.output, 40.0), "manual %g", pid.output);
	in.automatic = true;
	pid_input(&pid, &in);
	CHECK(near(pid.output, 40.0), "bump at the switch: %g", pid.output);
	CHECK(near(pid.integral, 30.0), "integral preset %g", pid.integral);
	/* Without an integral term there is nothing to preset: P at once. */
	in.ki = 0.0;
	in.automatic = false;
	pid_input(&pid, &in);
	in.automatic = true;
	pid_input(&pid, &in);
	CHECK(near(pid.output, 10.0), "ki 0: %g", pid.output);
}

static void limits(void)
{
	struct pid_inputs in = configured();
	struct pid pid;
	in.min = in.max = 5.0; /* equal: none */
	in.setpoint = 500.0;
	pid_start(&pid, &in);
	CHECK(pid.output == 500.0 && !pid.saturated, "equal limits %g", pid.output);
	in.min = 10.0; /* wrong way round: swapped */
	in.max = 0.0;
	pid_input(&pid, &in);
	CHECK(pid.output == 10.0 && pid.saturated, "swapped limits %g", pid.output);
	in.min = NAN; /* a NaN limit is none on its side */
	in.max = 600.0;
	pid_input(&pid, &in);
	CHECK(pid.output == 500.0 && !pid.saturated, "NaN limit %g", pid.output);
}

static void non_finite_holds(void)
{
	struct pid_inputs in = configured();
	struct pid pid;
	in.ki = 1.0;
	in.setpoint = 10.0;
	pid_start(&pid, &in);
	pid_sample(&pid, &in, 1.0);
	double held = pid.output;
	in.input = NAN; /* a sensor fault */
	pid_input(&pid, &in);
	pid_sample(&pid, &in, 1.0);
	CHECK(pid.output == held, "output moved without a measurement: %g", pid.output);
	CHECK(!pid.have_pv, "derivative not restarted");
}

int main(void)
{
	resting();
	proportional_on_input();
	integral_per_dt();
	conditional_integration();
	derivative_filter();
	reverse();
	bumpless();
	limits();
	non_finite_holds();
	printf(failures ? "%d failures\n" : "all PID tests passed\n", failures);
	return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
