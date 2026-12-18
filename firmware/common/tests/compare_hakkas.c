/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * The firmware PID core (../pid.c) against hakkas' process/PID block, driven
 * with the same random closed-loop sequences (mode switches, setpoint, gain
 * and manual changes, sensor faults): both must give the same output and
 * saturated flag at every step. Needs hakkas' debug build
 * (cmake --preset debug && cmake --build --preset debug in hakkas/); from
 * the workspace root:
 *
 *   H=hakkas F=colibri-drivers/firmware/common
 *   cc -std=c17 -DCJSON_NESTING_LIMIT=32 -DHAKKAS_QUEUE_CAPACITY=1024 \
 *      -I$H/src -I$H/build/debug/generated -I$F $F/tests/compare_hakkas.c $F/pid.c \
 *      $H/build/debug/libhakkas_core.a $H/build/debug/libhakkas_pal_posix.a -lm -lpthread \
 *      && ./a.out
 *
 * 2026-12-18: 600 000 steps, no difference.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "blocktypes/block_types.h"
#include "graphs/graph.h"
#include "graphs/runtime.h"
#include "pid.h"

static Runtime rt; static Graph *gr; static Block *blk;
static void drain(void) { runtime_drain(&rt, SIZE_MAX); }
static void setv(const char *port, Linkable v) { graph_add_initial(gr, "P", port, &v); linkable_clear(&v); drain(); }
static double hout(void) { return linkable_to_f64(block_output_value(blk, 0)); }
static bool hsat(void) { return linkable_to_bool(block_output_value(blk, 1)); }
static double frand(double a, double b) { return a + (b - a) * rand() / (double)RAND_MAX; }

int main(void)
{
	block_types_register_builtins();
	int worst_case = 0; double worst = 0; long sat_mismatch = 0, steps = 0;
	for (int seed = 1; seed <= 200; seed++) {
		srand(seed);
		runtime_init(&rt); gr = graph_create(&rt); blk = NULL;
		graph_create_block(gr, "P", block_types_get("process/PID"), NULL, &blk);
		struct pid_inputs in = {0};
		struct pid pid;
		uint64_t now = 0; runtime_set_now(&rt, now);
		in.kp = frand(0, 3); in.ki = frand(0, 0.5); in.kd = frand(0, 5);
		in.max_dgain = frand(0, 1) < 0.3 ? 0 : frand(1, 20);
		in.min = 0; in.max = frand(0, 1) < 0.2 ? 0 : 10; in.setpoint = frand(15, 40);
		in.input = 20; in.automatic = rand() & 1; in.manual = frand(0, 10);
		in.reverse = frand(0, 1) < 0.2;
		const char *nf[] = {"kp","ki","kd","max_dgain","min","max","setpoint","input","manual"};
		double *vf[] = {&in.kp,&in.ki,&in.kd,&in.max_dgain,&in.min,&in.max,&in.setpoint,&in.input,&in.manual};
		for (int i = 0; i < 9; i++) setv(nf[i], linkable_from_f64(*vf[i]));
		setv("reverse", linkable_from_bool(in.reverse)); setv("auto", linkable_from_bool(in.automatic));
		setv("sample_ms", linkable_from_f64(100));
		graph_start(gr); drain(); pid_start(&pid, &in);
		uint64_t last = now; double y = 20;
		for (int k = 0; k < 3000; k++) {
			now += 10; runtime_set_now(&rt, now);
			/* plant: tau 20 s, gain 3/V */
			double u = pid.output;
			y += 0.01 / 20.0 * ((in.reverse ? -3 : 3) * u - (y - 20));
			int r = rand() % 1000;
			if (r < 3) { in.automatic = !in.automatic; setv("auto", linkable_from_bool(in.automatic)); pid_input(&pid, &in); }
			else if (r < 5) { in.setpoint = frand(15, 45); setv("setpoint", linkable_from_f64(in.setpoint)); pid_input(&pid, &in); }
			else if (r < 6) { in.ki = frand(0,1) < 0.2 ? 0 : frand(0, 0.5); setv("ki", linkable_from_f64(in.ki)); pid_input(&pid, &in); }
			else if (r < 7) { in.kd = frand(0,1) < 0.2 ? 0 : frand(0, 5); setv("kd", linkable_from_f64(in.kd)); pid_input(&pid, &in); }
			else if (r < 8) { in.manual = frand(0, 10); setv("manual", linkable_from_f64(in.manual)); pid_input(&pid, &in); }
			if (k % 2 == 0) { /* a measurement every 20 ms; occasionally a fault */
				double pv = (k % 700 > 690) ? NAN : y;
				if (!(pv == in.input) && !(isnan(pv) && isnan(in.input))) {
					in.input = pv; setv("input", linkable_from_f64(pv)); pid_input(&pid, &in);
				}
			}
			runtime_fire_timers(&rt, now); drain();
			if (now - last >= 100) { pid_sample(&pid, &in, (double)(now - last) / 1000.0); last = now; }
			double d = fabs(hout() - pid.output) / fmax(1.0, fabs(hout()));
			if (d > worst) { worst = d; worst_case = seed; }
			if (hsat() != pid.saturated) { if (sat_mismatch < 8) printf("seed %d k %d: hakkas %.9g sat %d, fw %.9g sat %d, auto %d min %g max %g\n", seed, k, hout(), hsat(), pid.output, pid.saturated, in.automatic, in.min, in.max); sat_mismatch++; }
			steps++;
		}
		graph_destroy(gr); runtime_deinit(&rt);
	}
	printf("steps %ld, worst relative difference %.3g (seed %d), saturated mismatches %ld\n", steps, worst, worst_case, sat_mismatch);
	return worst > 1e-3 || sat_mismatch > 0;
}
