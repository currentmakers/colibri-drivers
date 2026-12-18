/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * Colibri Pt100 (rev A): 1 Pt100 input, 2-, 3- or 4-wire.
 *
 * Hardware (colibri_pt100 rev A netlist, e2da04a): one MAX31865 on the slot
 * SPI, ~CS = the slot's ~CS0 (sub-device 0), reference resistor R1 = 390 Ω
 * 0.1 %. FORCE+ on terminal a, RTDIN+ on b, RTDIN- on c, FORCE- on d. The
 * jumpers JP1 (FORCE2 to a or GND) and JP2 (c to d) select the wiring; the
 * converter's 3-wire bit must match, so the module has a "three_wire" output
 * that the installer sets with the jumpers.
 */
#define SENSORS 1
#define SUB_ADDRESS(i) 0
#define R_REF 390
#define R_ZERO 100
#define THREE_WIRE_CHANNEL 1
#include "../common/max31865.c"
