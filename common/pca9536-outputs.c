/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * Shared code for the I/O modules whose outputs are pins of a PCA9536 4-bit
 * I2C expander (fixed address 0x41): SSR, Relay and TRIAC1. A module's driver
 * defines OUTPUTS (1-4: pins IO0..IO(OUTPUTS-1) are outputs 1..OUTPUTS) and
 * ACTIVE_LOW (1 when a low pin switches the output on), then includes this
 * file. Each module is its own position-independent binary, so the code is
 * compiled into every driver rather than linked as a library.
 *
 * Events: COLIBRI_EVENT_TYPE_OUTPUT with parameter 1..OUTPUTS, value bit 0 =
 * on. No calibration.
 */
#include "colibri-sdk/colibri.h"
#include "colibri-sdk/colibri-io.h"

#if !defined(OUTPUTS) || OUTPUTS < 1 || OUTPUTS > 4
#error "define OUTPUTS (1-4) before including pca9536-outputs.c"
#endif
#ifndef ACTIVE_LOW
#error "define ACTIVE_LOW (0 or 1) before including pca9536-outputs.c"
#endif

#define PCA9536_ADDRESS 0x41
#define PCA9536_OUTPUT 0x01
#define PCA9536_CONFIG 0x03
#define OUTPUT_MASK ((uint8_t)((1u << OUTPUTS) - 1u))

static const Host_API_t* host = NULL;

static uint8_t on = 0; /* bit i: output i+1 is on */
static uint8_t buf[2];

static void write_register(uint8_t reg, uint8_t value)
{
    buf[0] = reg;
    buf[1] = value;
    host->i2c_write(PCA9536_ADDRESS, buf, sizeof(buf));
}

/* The output register's pin levels for the wanted on/off states. */
static uint8_t levels(void)
{
#if ACTIVE_LOW
    return (uint8_t)(~on & 0x0F);
#else
    return on;
#endif
}

/*
 * The output register first, then the directions. After a reset the PCA9536
 * output register reads 0x0F and every pin is an input, which the module's
 * resistors hold off; writing the directions first would switch an
 * active-high output on for a moment. Unused pins stay inputs (bits 4-7 of
 * the configuration register are unused and read as 1).
 */
static void apply(void)
{
    write_register(PCA9536_OUTPUT, levels());
    write_register(PCA9536_CONFIG, (uint8_t)(0xF0 | (~OUTPUT_MASK & 0x0F)));
}

static void set(int32_t channel, bool value)
{
    if (channel < 1 || channel > OUTPUTS)
    {
        return;
    }
    uint8_t bit = (uint8_t)(1u << (channel - 1));
    on = value ? (on | bit) : (on & ~bit);
    write_register(PCA9536_OUTPUT, levels());
}

static void driver_init(uint16_t slot_number, uint8_t* calibration_data)
{
    (void)calibration_data;
    on = 0;
    apply();
    event_t to = (event_t){.io = true, .type = COLIBRI_EVENT_TYPE_OUTPUT, .slot = slot_number};
    for (uint16_t channel = 1; channel <= OUTPUTS; channel++)
    {
        to.parameter = channel;
        host->subscribe(to);
    }
}

static void driver_event(event_t event, int64_t value)
{
    switch (event.type)
    {
    case COLIBRI_EVENT_TYPE_TIME_PERIOD:
        // Re-assert both registers, in case the module lost power or the
        // expander was reset.
        apply();
        break;
    case COLIBRI_EVENT_TYPE_OUTPUT:
        set(event.parameter, (value & 1) != 0);
        break;
    default:
        break;
    }
}

// The entry point. The linker script places this at the exact start of the binary.
__attribute__((section(".module_entry")))
const Driver_Interface_t* driver_load(const Host_API_t* host_api)
{
    host = host_api;

    static const Driver_Interface_t driver_vmt = {
        .initialize = driver_init,
        .event = driver_event
    };

    return &driver_vmt;
}
