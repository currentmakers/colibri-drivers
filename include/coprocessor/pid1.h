/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * Co-processor registers of the Colibri PID1. See coprocessor.h for the
 * transport. The regulator runs on the co-processor and keeps running with
 * its last settings if the host stops talking to it. After power-up it is in
 * manual with output 0 V and no sampling, as hakkas' process/PID at rest.
 *
 * Measurements (read-only):
 *   0x10 f32 temperature, °C (Pt1000, Callendar-Van Dusen)
 *   0x14 f32 output, V (what the DAC is set to)
 *   0x18 u8  flags: bit 0 saturated (output at a limit), bit 1 sensor fault,
 *            bit 2 in automatic
 *   0x19 u8  MAX31865 fault status register, last fault
 *   0x1C f32 RTD resistance, Ω (after calibration)
 *
 * Settings (read/write), the module's output channels, in descriptor order:
 *   0x20 f32 setpoint, °C
 *   0x24 f32 kp
 *   0x28 f32 ki, 1/s
 *   0x2C f32 kd, s
 *   0x30 f32 max_dgain (<= 0: no limit)
 *   0x34 f32 min, V
 *   0x38 f32 max, V (equal limits: none, then 0-10.49 V)
 *   0x3C f32 manual, V
 *   0x40 f32 sample_ms (<= 0: no sampling)
 *   0x44 u8  reverse
 *   0x45 u8  auto
 *
 * Calibration (read/write, written by the host driver from the module EEPROM
 * at start-up; plausibility-checked, else the nominal value):
 *   0x60 f32 DAC gain, counts per volt (nominal 4096 / 10.486 = 390.6)
 *   0x64 f32 RTD gain (nominal 1)
 *   0x68 f32 RTD offset, Ω (nominal 0)
 */
#ifndef COPROCESSOR_PID1_H
#define COPROCESSOR_PID1_H

#define PID1_REG_TEMPERATURE 0x10
#define PID1_REG_OUTPUT 0x14
#define PID1_REG_FLAGS 0x18
#define PID1_REG_RTD_FAULT 0x19
#define PID1_REG_RESISTANCE 0x1C
#define PID1_MEASUREMENTS_SIZE 0x10

#define PID1_FLAG_SATURATED 0x01
#define PID1_FLAG_FAULT 0x02
#define PID1_FLAG_AUTO 0x04

#define PID1_REG_SETPOINT 0x20
#define PID1_REG_KP 0x24
#define PID1_REG_KI 0x28
#define PID1_REG_KD 0x2C
#define PID1_REG_MAX_DGAIN 0x30
#define PID1_REG_MIN 0x34
#define PID1_REG_MAX 0x38
#define PID1_REG_MANUAL 0x3C
#define PID1_REG_SAMPLE_MS 0x40
#define PID1_REG_REVERSE 0x44
#define PID1_REG_AUTO 0x45

#define PID1_REG_DAC_GAIN 0x60
#define PID1_REG_RTD_GAIN 0x64
#define PID1_REG_RTD_OFFSET 0x68

#define PID1_NOMINAL_DAC_GAIN (4096.0f / 10.486f)
#define PID1_FULL_SCALE_V 10.486f

#endif
