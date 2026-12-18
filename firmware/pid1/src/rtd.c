/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 */
#include "rtd.h"

#include <math.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/spi.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(rtd, LOG_LEVEL_INF);

#define R_REF 3900.0f
#define R_ZERO 1000.0f

#define REG_CONFIG 0x00
#define REG_RTD 0x01
#define REG_FAULT 0x07
#define WRITE 0x80
#define CONFIG_VBIAS 0x80
#define CONFIG_AUTO 0x40
#define CONFIG_FAULT_CLEAR 0x02
#define CONFIG_50HZ 0x01
#define CONFIG (CONFIG_VBIAS | CONFIG_AUTO | CONFIG_50HZ)

/* MAX31865: SPI mode 1 or 3, up to 5 MHz. */
static const struct spi_dt_spec spi = SPI_DT_SPEC_GET(
	DT_NODELABEL(rtd), SPI_OP_MODE_MASTER | SPI_WORD_SET(8) | SPI_TRANSFER_MSB | SPI_MODE_CPHA);
static const struct gpio_dt_spec drdy = GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), drdy_gpios);

static int transfer(uint8_t *tx, uint8_t *rx, size_t length)
{
	struct spi_buf tb = {.buf = tx, .len = length};
	struct spi_buf rb = {.buf = rx, .len = length};
	struct spi_buf_set ts = {.buffers = &tb, .count = 1};
	struct spi_buf_set rs = {.buffers = &rb, .count = 1};
	return spi_transceive_dt(&spi, &ts, rx ? &rs : NULL);
}

static int write_register(uint8_t reg, uint8_t value)
{
	uint8_t tx[2] = {WRITE | reg, value};
	return transfer(tx, NULL, sizeof(tx));
}

static int read_registers(uint8_t reg, uint8_t *data, size_t length)
{
	uint8_t tx[4] = {reg, 0, 0, 0};
	uint8_t rx[4];
	if (length > 3) {
		return -EINVAL;
	}
	int ret = transfer(tx, rx, length + 1);
	for (size_t i = 0; i < length; i++) {
		data[i] = rx[i + 1];
	}
	return ret;
}

int rtd_init(void)
{
	if (!spi_is_ready_dt(&spi) || !gpio_is_ready_dt(&drdy)) {
		LOG_ERR("SPI or ~DRDY not ready");
		return -ENODEV;
	}
	gpio_pin_configure_dt(&drdy, GPIO_INPUT);
	return write_register(REG_CONFIG, CONFIG | CONFIG_FAULT_CLEAR);
}

void rtd_poll(struct rtd_reading *r, float gain, float offset)
{
	r->fresh = false;
	if (gpio_pin_get_dt(&drdy) <= 0) {
		return; /* no new conversion */
	}
	uint8_t raw[2];
	if (read_registers(REG_RTD, raw, 2) < 0) {
		return;
	}
	uint16_t code = (uint16_t)((raw[0] << 8 | raw[1]) >> 1);
	bool fault = (raw[1] & 0x01) != 0 || code == 0 || code == 0x7FFF;

	r->fresh = true;
	if (fault) {
		uint8_t status = 0;
		read_registers(REG_FAULT, &status, 1);
		if (!r->fault || status != r->fault_status) {
			LOG_WRN("sensor fault, status 0x%02x, code %u", status, code);
		}
		r->fault_status = status;
		write_register(REG_CONFIG, CONFIG | CONFIG_FAULT_CLEAR);
		r->fault = true;
		return;
	}
	r->fault = false;
	r->resistance = (float)code * R_REF / 32768.0f * gain + offset;
	r->temperature = rtd_temperature(r->resistance);
}

float rtd_temperature(float resistance)
{
	/* IEC 60751: R = R0 (1 + A t + B t^2) for t >= 0. */
	const float a = 3.9083e-3f, b = -5.775e-7f;
	float ratio = resistance / R_ZERO;
	if (ratio >= 1.0f) {
		return (-a + sqrtf(a * a - 4.0f * b * (1.0f - ratio))) / (2.0f * b);
	}
	/* Below 0 °C: a fit of the full Callendar-Van Dusen equation (within
	 * 0.001 °C down to -200 °C), as colibri-drivers/common/max31865.c. */
	float x = ratio * 100.0f;
	return -242.02f + x * (2.2228f + x * (2.5859e-3f + x * (-4.8260e-6f +
		x * (-2.8183e-8f + x * 1.5243e-10f))));
}
