/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 */
#include "dac.h"

#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(dac, LOG_LEVEL_INF);

#define ADDRESS 0x60
#define CMD_WRITE_DAC_EEPROM 0x60

static const struct device *const bus = DEVICE_DT_GET(DT_NODELABEL(dac_i2c));
static int last_code = -1;

static int write_fast(uint16_t code)
{
	uint8_t tx[2] = {(uint8_t)(code >> 8) & 0x0F, (uint8_t)code};
	return i2c_write(bus, tx, sizeof(tx), ADDRESS);
}

int dac_init(void)
{
	if (!device_is_ready(bus)) {
		LOG_ERR("I2C2 not ready");
		return -ENODEV;
	}
	int ret = write_fast(0);
	if (ret < 0) {
		LOG_ERR("MCP4725 not answering: %d", ret);
		return ret;
	}
	last_code = 0;
	/* Power-on value: 0 V, written to its EEPROM once if it is not. */
	uint8_t status[5];
	if (i2c_read(bus, status, sizeof(status), ADDRESS) == 0 &&
	    (status[3] != 0 || status[4] != 0)) {
		uint8_t tx[3] = {CMD_WRITE_DAC_EEPROM, 0, 0};
		i2c_write(bus, tx, sizeof(tx), ADDRESS);
		LOG_INF("MCP4725 power-on value set to 0");
	}
	return 0;
}

float dac_set(float volts, float counts_per_volt)
{
	float counts = volts * counts_per_volt + 0.5f;
	int code = !(counts > 0.0f) ? 0 : (counts >= 4095.0f ? 4095 : (int)counts);
	if (code != last_code && write_fast((uint16_t)code) == 0) {
		last_code = code;
	}
	return last_code < 0 ? 0.0f : (float)last_code / counts_per_volt;
}
