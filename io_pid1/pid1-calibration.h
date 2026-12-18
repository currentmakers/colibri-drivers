/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * Colibri PID1 calibration, at the start of the EEPROM's 128-byte calibration
 * area. Blank (0xFF) or implausible values mean nominal.
 */
#ifndef PID1_CALIBRATION_H
#define PID1_CALIBRATION_H

typedef struct
{
    float dac_k;  /* DAC counts per volt at terminal d (nominal 390.6) */
    float rtd_k;  /* RTD resistance gain (nominal 1) */
    float rtd_m;  /* RTD resistance offset, Ω (nominal 0) */
} calibration_t;

#endif
