/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * Co-processor registers of the digital-input modules, Colibri DII (2 inputs)
 * and DIU (4 inputs). See coprocessor.h for the transport. All read-only.
 *
 *   0x10        u8  number of inputs
 *   0x11        u8  states, bit i = input i+1 active
 *   0x20 + 16*i     input i+1 (i = 0..3):
 *     +0        u8  state, 1 = active (DII: energised; DIU: contact closed)
 *     +4        u32 pulse count: activations since power-up, rolling over
 *     +8        f32 frequency in Hz, from the last full period; it decays as
 *                   1/(time since the last activation) once that is longer
 *                   than the period, and is 0 after DI_IDLE_MS
 *     +12       f32 duty cycle in % (active time / period); 0 or 100 when idle
 */
#ifndef COPROCESSOR_DIGITAL_INPUTS_H
#define COPROCESSOR_DIGITAL_INPUTS_H

#define DI_MAX_INPUTS 4
#define DI_REG_COUNT 0x10
#define DI_REG_STATES 0x11
#define DI_REG_INPUT(i) (0x20 + 16 * (i))
#define DI_INPUT_STATE 0
#define DI_INPUT_COUNT 4
#define DI_INPUT_FREQUENCY 8
#define DI_INPUT_DUTY 12
#define DI_INPUT_SIZE 16
#define DI_IDLE_MS 60000

#endif
