/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 */
#include "watchdog.h"

#include <zephyr/device.h>
#include <zephyr/drivers/watchdog.h>

static const struct device *const wdt = DEVICE_DT_GET_OR_NULL(DT_ALIAS(watchdog0));
static int channel = -1;

void watchdog_start(uint32_t timeout_ms)
{
	if (wdt == NULL || !device_is_ready(wdt)) {
		return;
	}
	struct wdt_timeout_cfg cfg = {.window = {.min = 0, .max = timeout_ms},
				      .flags = WDT_FLAG_RESET_SOC};
	channel = wdt_install_timeout(wdt, &cfg);
	if (channel >= 0 && wdt_setup(wdt, WDT_OPT_PAUSE_HALTED_BY_DBG) < 0) {
		channel = -1;
	}
}

void watchdog_feed(void)
{
	if (channel >= 0) {
		wdt_feed(wdt, channel);
	}
}
