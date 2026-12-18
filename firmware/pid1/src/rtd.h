/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * The PID1's MAX31865 (2-wire Pt1000, Rref 3.9 kΩ), read directly on SPI2.
 */
#ifndef PID1_RTD_H
#define PID1_RTD_H

#include <stdbool.h>
#include <stdint.h>

struct rtd_reading {
	bool fresh;       /* a new conversion was read */
	bool fault;       /* sensor open or shorted */
	uint8_t fault_status; /* the MAX31865 fault register, when it reported one */
	float resistance; /* Ω, after calibration */
	float temperature; /* °C */
};

int rtd_init(void);
/* Reads a conversion if one is ready (~DRDY low). */
void rtd_poll(struct rtd_reading *r, float gain, float offset);
/* Callendar-Van Dusen, Pt (alpha 0.00385), R0 = 1000 Ω. */
float rtd_temperature(float resistance);

#endif
