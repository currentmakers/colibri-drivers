/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * Colibri FET (rev B): 4 MOSFET outputs, 1 A, 60 V, low side (GNDPWR).
 *
 * Hardware (colibri_fet netlist): a PCA9536 4-bit I2C expander at 0x41 on the
 * slot I2C. Each pin drives one IRLL110 gate through a resistor and, in
 * parallel, a 2N7002 that lights the output's LED; high = on:
 *   output 1 = IO0 -> Q5 -> terminal A
 *   output 2 = IO1 -> Q6 -> terminal B
 *   output 3 = IO2 -> Q7 -> terminal C
 *   output 4 = IO3 -> Q8 -> terminal D
 * Pull-downs keep the gates off until the expander drives them.
 *
 * Events: COLIBRI_EVENT_TYPE_OUTPUT with parameter 1..4, value bit 0 = on.
 * No calibration.
 */
#include "colibri-sdk/colibri.h"
#include "colibri-sdk/colibri-io.h"

#define PCA9536_ADDRESS 0x41
#define PCA9536_OUTPUT 0x01
#define PCA9536_CONFIG 0x03
#define FET_OUTPUTS 4

static const Host_API_t* host = NULL;

static uint8_t output = 0;
static uint8_t buf[2];
static uint16_t slot;

static void write_register(uint8_t reg, uint8_t value)
{
    buf[0] = reg;
    buf[1] = value;
    host->i2c_write(PCA9536_ADDRESS, buf, sizeof(buf));
}

static void set(int32_t channel, bool value)
{
    if (channel < 1 || channel > FET_OUTPUTS)
    {
        return;
    }
    uint8_t bit = (uint8_t)(1u << (channel - 1));
    output = value ? (output | bit) : (output & ~bit);
    write_register(PCA9536_OUTPUT, output);
}

static void driver_init(uint16_t slot_number, uint8_t* calibration_data)
{
    (void)calibration_data;
    slot = slot_number;
    output = 0;
    // Output register first (all off), then the pins as outputs.
    write_register(PCA9536_OUTPUT, output);
    write_register(PCA9536_CONFIG, 0xF0); // IO0..IO3 outputs, bits 4-7 unused
    event_t to = (event_t){.io = true, .type = COLIBRI_EVENT_TYPE_OUTPUT, .slot = slot_number};
    for (uint16_t channel = 1; channel <= FET_OUTPUTS; channel++)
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
        // Re-assert the outputs, in case the module lost power or the
        // expander was reset.
        write_register(PCA9536_OUTPUT, output);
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
