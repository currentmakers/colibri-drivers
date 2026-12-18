/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * The PID1's MCP4725 (0x60, REF3040) on I2C2, driving terminal d (0-10.49 V).
 */
#ifndef PID1_DAC_H
#define PID1_DAC_H

int dac_init(void);
/* Sets the output in volts (clamped to 0..full scale); counts per volt from
 * the calibration. Returns the voltage set, after rounding to a count. */
float dac_set(float volts, float counts_per_volt);

#endif
