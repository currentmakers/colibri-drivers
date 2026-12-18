/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * Colibri TRIAC1 (rev C): 4 triac outputs (Z0107MN, zero-crossing LTV-3063
 * opto-triac drivers).
 *
 * Hardware (colibri_triac1 rev C netlist, 861b293): a PCA9536 at 0x41. Each
 * opto LED's anode is on +3V3 through 120 Ω and its cathode on an expander
 * pin, together with the indicator LED (470 Ω); a LOW pin switches the
 * output on:
 *   output 1 = IO0 (OUT1) -> U2 -> D5
 *   output 2 = IO1 (OUT2) -> U5 -> D7
 *   output 3 = IO2 (OUT3) -> U6 -> D6
 *   output 4 = IO3 (OUT4) -> U7 -> D8
 * While the pins are inputs (after reset) no LED current flows, so all
 * outputs are off.
 */
#define OUTPUTS 4
#define ACTIVE_LOW 1
#include "../common/pca9536-outputs.c"
