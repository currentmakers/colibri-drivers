/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * Colibri AQV (rev C): 2 analog outputs, 0-10 V.
 *
 * Hardware (colibri_aqv rev C netlist, dbd53eb): two MCP4725A0 12-bit DACs on
 * the slot I2C, supplied and referenced by a REF3040 (4.096 V). Each output is
 * the DAC voltage / 2 x 5.12 (LM358, 100 Ω + 1 nF inside the loop):
 *   output 1 = U1, A0 = GND  = 0x60 -> U3B -> terminal b
 *   output 2 = U2, A0 = 3.3V = 0x61 -> U3A -> terminal d
 * Full scale is 4.096 V x 2.56 = 10.49 V, 2.56 mV per count, so the nominal
 * gain is 4096 / 10.486 = 390.6 counts per volt. The LM358 reaches 10 V on a
 * rev C carrier (13.5 V rail), about 8.9 V worst case on rev B (12 V).
 *
 * Calibration (aqv-calibration.h, written by colibri-runtime/tools/calibrate.py
 * --module io_aqv): per output the DAC address and k in DAC counts per volt;
 * m is not used (the DAC cannot go below 0, so there is no offset to correct).
 * A blank or implausible calibration (0xFF bytes) falls back to the nominal
 * gain and the addresses above.
 *
 * The MCP4725's power-on output comes from its own EEPROM, mid-scale (about
 * 5.2 V at the terminal) from the factory. The driver reads it at start-up and
 * sets it to 0 V once, so a module that powers up (or browns out) without the
 * host driving it never sends a valve or damper to half.
 *
 * Events: COLIBRI_EVENT_TYPE_OUTPUT with parameter 1..2, the wanted voltage as
 * f32. Values outside 0..10.49 V are clamped.
 */
#include "colibri-sdk/colibri-io.h"
#include "colibri-sdk/colibri.h"
#include "aqv-calibration.h"

#define OUTPUTS 2
#define NOMINAL_K (4096.0f / 10.486f)
#define DAC_MAX 4095
/* MCP4725 "write DAC register and EEPROM" command (C2..C0 = 011), PD = 00. */
#define MCP4725_WRITE_DAC_AND_EEPROM 0x60

static const Host_API_t* host = NULL;
static uint8_t buffer[5];
static uint8_t address[OUTPUTS];
static float gain[OUTPUTS];

static bool plausible_address(uint32_t a)
{
    return (a & ~7u) == 0x60; // MCP4725: 0x60-0x67
}

static bool plausible_gain(float k)
{
    // k != k is NaN (a blank EEPROM).
    return !(k != k) && k > 0.8f * NOMINAL_K && k < 1.2f * NOMINAL_K;
}

static void write_dac(uint8_t device, uint16_t value)
{
    // Fast mode: byte 0 = 0b0000dddd (fast write, normal power), dddd = bits
    // 11-8, byte 1 = bits 7-0.
    buffer[0] = (uint8_t)(value >> 8);
    buffer[1] = (uint8_t)(value & 0xFF);
    host->i2c_write(device, buffer, 2);
}

/* Make the DAC's power-on value 0 V, writing its EEPROM only if needed. */
static void zero_power_on_value(uint8_t device)
{
    // A read returns: status, DAC register (2 bytes), EEPROM (2 bytes:
    // PD1 PD0 x D11-D8, D7-D0).
    if (host->i2c_read(device, buffer, 5) != 0)
    {
        host->log_value("aqv: no DAC at ", device);
        return;
    }
    if (buffer[3] == 0 && buffer[4] == 0)
    {
        return;
    }
    buffer[0] = MCP4725_WRITE_DAC_AND_EEPROM;
    buffer[1] = 0;
    buffer[2] = 0;
    host->i2c_write(device, buffer, 3);
}

static void driver_init(uint16_t slot_number, uint8_t* calibration_data)
{
    const calibration_t* calibration = (const calibration_t*)calibration_data;
    const uint32_t devices[OUTPUTS] = {calibration->device1, calibration->device2};
    const float ks[OUTPUTS] = {calibration->k1, calibration->k2};
    for (uint8_t i = 0; i < OUTPUTS; i++)
    {
        address[i] = plausible_address(devices[i]) ? (uint8_t)devices[i] : (uint8_t)(0x60 + i);
        gain[i] = plausible_gain(ks[i]) ? ks[i] : NOMINAL_K;
        write_dac(address[i], 0);
        zero_power_on_value(address[i]);
    }

    event_t to = (event_t){.io = true, .type = COLIBRI_EVENT_TYPE_OUTPUT, .slot = slot_number};
    for (uint16_t channel = 1; channel <= OUTPUTS; channel++)
    {
        to.parameter = channel;
        host->subscribe(to);
    }
}

static void driver_event(event_t event, int64_t value)
{
    if (event.type != COLIBRI_EVENT_TYPE_OUTPUT || event.parameter < 1 || event.parameter > OUTPUTS)
    {
        return;
    }
    // The event bus carries an int64_t: the wanted voltage's float bit
    // pattern is in its low 4 bytes.
    float volts;
    __builtin_memcpy(&volts, &value, sizeof(volts));
    uint8_t i = (uint8_t)(event.parameter - 1);
    float counts = volts * gain[i];
    uint16_t dac;
    if (!(counts > 0.0f)) // also NaN
    {
        dac = 0;
    }
    else if (counts >= (float)DAC_MAX)
    {
        dac = DAC_MAX;
    }
    else
    {
        dac = (uint16_t)(counts + 0.5f);
    }
    write_dac(address[i], dac);
}

// The entry point. The linker script places this at the exact start of the binary.
__attribute__((section(".module_entry")))
const Driver_Interface_t* driver_load(const Host_API_t* host_api)
{
    host = host_api;

    static const Driver_Interface_t driver_vmt = {
        .initialize = driver_init,
        .event = driver_event,
    };

    return &driver_vmt;
}
