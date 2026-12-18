/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * The independent watchdog, fed by the co-processor's main loop.
 */
#ifndef FIRMWARE_WATCHDOG_H
#define FIRMWARE_WATCHDOG_H

#include <stdint.h>

/* timeout_ms: how long the main loop may go without feeding it. */
void watchdog_start(uint32_t timeout_ms);
void watchdog_feed(void);

#endif
