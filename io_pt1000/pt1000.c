/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * Colibri Pt1000 (rev C): 2 Pt1000 inputs, 2-wire.
 *
 * Hardware (colibri_pt1000 rev C netlist, 4330bfe): two MAX31865 on the slot
 * SPI, reference resistors R1/R2 = 3.9 kΩ 0.1 %:
 *   input 1 = U2, terminals a/b, ~CS = OR(~CS0, ~CS1): sub-device 1
 *   input 2 = U3, terminals c/d, ~CS = OR(~CS0, ~CS2): sub-device 2
 * (sub-device bit 0 asserts ~SPICS1, bit 1 ~SPICS2; see colibri-runtime
 * src/slots/spi.c). FORCE+ and RTDIN+ are joined, as are FORCE- and RTDIN-.
 */
#define SENSORS 2
#define SUB_ADDRESS(i) ((uint8_t)(1u << (i)))
#define R_REF 3900
#define R_ZERO 1000
#define THREE_WIRE_CHANNEL 0
#include "../common/max31865.c"
