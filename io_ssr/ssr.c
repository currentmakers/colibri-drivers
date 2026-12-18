/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * Colibri SSR (rev C): 2 solid-state relays (AQY212GSX).
 *
 * Hardware (colibri_ssr rev C netlist, ac9b107): a PCA9536 at 0x41. Each pin
 * drives a relay's LED through a resistor and, in parallel, the gate of the
 * transistor that lights the output's indicator; high = on:
 *   output 1 = IO0 -> U2 -> terminals a/b
 *   output 2 = IO1 -> U5 -> terminals c/d
 * IO2 and IO3 are not connected.
 *
 * Until 2026-12-18 this driver used the channel number as the bit number, so
 * output 1 switched c/d and output 2 drove the unconnected IO2.
 */
#define OUTPUTS 2
#define ACTIVE_LOW 0
#include "../common/pca9536-outputs.c"
