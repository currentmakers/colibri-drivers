/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * Colibri Relay (rev A): 1 SPDT relay (Omron G6K-2F-Y, 5 V coil).
 *
 * Hardware (colibri_relay rev A netlist, 5a05ad5): a PCA9536 at 0x41. IO0
 * drives the coil transistor Q2 (through 470 Ω) and the indicator transistor
 * Q1, with a 10 k pull-down; high = coil energised:
 *   output 1 = IO0 -> Q2 -> K1 (common b, contacts a and c)
 * IO1-IO3 are not connected.
 */
#define OUTPUTS 1
#define ACTIVE_LOW 0
#include "../common/pca9536-outputs.c"
