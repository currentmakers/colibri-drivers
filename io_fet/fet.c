/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * Colibri FET (rev C): 4 MOSFET outputs, 1 A, low side (GNDPWR).
 *
 * Hardware (colibri_fet rev C netlist, 5e647d8): a TCA6408A 8-bit I2C expander
 * on the slot I2C, ADDR to GND = 0x20, VCCP on +5 V so the gates are driven
 * at 5 V. Each of P0-P3 drives one DMN10H220L gate through 470 Ω (with a 10 k
 * pull-down to GNDPWR) and, in parallel, an AO3400A that lights the output's
 * LED; high = on:
 *   output 1 = P0 -> Q5 -> terminal A
 *   output 2 = P1 -> Q6 -> terminal B
 *   output 3 = P2 -> Q7 -> terminal C
 *   output 4 = P3 -> Q8 -> terminal D
 * P4-P7 and ~INT are not connected. The expander's ~RESET is the slot ~RESET
 * (pin 52), released by the host before the driver is loaded.
 *
 * The TCA6408A's register map matches the PCA9536 of rev B (1 = output,
 * 3 = configuration), but its address does not, and rev B is not supported.
 *
 * Events: COLIBRI_EVENT_TYPE_OUTPUT with parameter 1..4, value bit 0 = on.
 * No calibration.
 */
#include "colibri-sdk/colibri.h"
#include "colibri-sdk/colibri-io.h"

#define TCA6408A_ADDRESS 0x20
#define TCA6408A_OUTPUT 0x01
#define TCA6408A_CONFIG 0x03
#define FET_OUTPUTS 4

static const Host_API_t* host = NULL;

static uint8_t output = 0;
static uint8_t buf[2];
static uint16_t slot;

static void write_register(uint8_t reg, uint8_t value)
{
    buf[0] = reg;
    buf[1] = value;
    host->i2c_write(TCA6408A_ADDRESS, buf, sizeof(buf));
}

/*
 * The output register first, then every pin as an output. After a reset the
 * TCA6408A's output register reads 0xFF, so the other order would switch all
 * four outputs on for a moment. P4-P7 are unconnected: driven low rather than
 * left as floating inputs.
 */
static void apply(void)
{
    write_register(TCA6408A_OUTPUT, output);
    write_register(TCA6408A_CONFIG, 0x00);
}

static void set(int32_t channel, bool value)
{
    if (channel < 1 || channel > FET_OUTPUTS)
    {
        return;
    }
    uint8_t bit = (uint8_t)(1u << (channel - 1));
    output = value ? (output | bit) : (output & ~bit);
    write_register(TCA6408A_OUTPUT, output);
}

static void driver_init(uint16_t slot_number, uint8_t* calibration_data)
{
    (void)calibration_data;
    slot = slot_number;
    output = 0;
    apply();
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
        // Re-assert both registers, in case the module lost power or the
        // expander was reset: a reset also turns every pin back into an input,
        // which the pull-downs hold off.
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
