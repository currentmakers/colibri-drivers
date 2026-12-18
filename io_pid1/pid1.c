/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * Colibri PID1 (rev C): a PID regulator, Pt1000 in and 0-10 V out, that runs
 * on the module's STM32C071 (colibri-drivers/firmware/pid1). This driver only
 * connects the module's channels to the co-processor's registers
 * (include/coprocessor/pid1.h):
 *
 *   outputs (OUTPUT 1..11, written to the settings registers):
 *     1 setpoint  2 kp  3 ki  4 kd  5 max_dgain  6 min  7 max   (f32)
 *     8 reverse  9 auto  (bit)       10 manual  11 sample_ms    (f32)
 *   inputs (MEASURED_VALUE, published when they change):
 *     1 ai (°C, f32)  2 output (V, f32)  3 saturated (bit)  4 fault (bit)
 *
 * The regulator keeps running if the host stops. If the co-processor
 * restarts (its uptime goes back), it is at rest again (manual, 0 V): the
 * driver writes the calibration and the last value of every setting again.
 */
#include "colibri-sdk/colibri-io.h"
#include "colibri-sdk/colibri.h"
#include "coprocessor/pid1.h"
#include "pid1-calibration.h"

static const Host_API_t* host = NULL;

#include "../common/coprocessor-link.c"

#define MODEL_ID 9
#define SETTINGS 11

/* Register and width of each output channel, in channel order. */
static const uint8_t setting_register[SETTINGS] = {
    PID1_REG_SETPOINT, PID1_REG_KP,  PID1_REG_KI,      PID1_REG_KD,     PID1_REG_MAX_DGAIN, PID1_REG_MIN,
    PID1_REG_MAX,      PID1_REG_REVERSE, PID1_REG_AUTO, PID1_REG_MANUAL, PID1_REG_SAMPLE_MS,
};

static uint16_t slot;
static bool present;
static bool published;
static float calibration[3];
static uint32_t setting_value[SETTINGS];
static bool setting_known[SETTINGS];
static uint32_t last_uptime;
/* Uptime (0x08) through the measurements (0x10-0x1F). */
static uint8_t data[4 + 4 + PID1_MEASUREMENTS_SIZE];
static uint32_t last_temperature;
static uint32_t last_output;
static uint8_t last_flags;

static bool is_bit(uint8_t i)
{
    return setting_register[i] == PID1_REG_REVERSE || setting_register[i] == PID1_REG_AUTO;
}

static void write_setting(uint8_t i)
{
    if (is_bit(i))
    {
        uint8_t v = (setting_value[i] & 1) ? 1 : 0;
        coprocessor_write(setting_register[i], &v, 1);
    }
    else
    {
        coprocessor_write(setting_register[i], &setting_value[i], 4);
    }
}

static void restore(void)
{
    coprocessor_write(PID1_REG_DAC_GAIN, calibration, sizeof(calibration));
    for (uint8_t i = 0; i < SETTINGS; i++)
    {
        if (setting_known[i])
        {
            write_setting(i);
        }
    }
}

static void publish(uint16_t parameter, int64_t value)
{
    host->publish((event_t){.io = true, .slot = (uint8_t)slot, .type = COLIBRI_EVENT_TYPE_MEASURED_VALUE,
                            .parameter = parameter},
                  value);
}

static void poll(void)
{
    if (!present)
    {
        present = coprocessor_present(MODEL_ID);
        if (!present)
        {
            return;
        }
        restore();
    }
    if (coprocessor_read(COPROCESSOR_REG_UPTIME, data, sizeof(data)) != 0)
    {
        return;
    }
    uint32_t uptime = get_u32(&data[0]);
    if (uptime < last_uptime)
    {
        host->log("pid1: co-processor restarted");
        restore();
    }
    last_uptime = uptime;

    const uint8_t* m = &data[8]; /* register 0x10 */
    uint32_t temperature = get_u32(&m[PID1_REG_TEMPERATURE - 0x10]);
    uint32_t output = get_u32(&m[PID1_REG_OUTPUT - 0x10]);
    uint8_t flags = m[PID1_REG_FLAGS - 0x10];
    if (!published || temperature != last_temperature)
    {
        publish(1, temperature);
    }
    if (!published || output != last_output)
    {
        publish(2, output);
    }
    if (!published || ((flags ^ last_flags) & PID1_FLAG_SATURATED))
    {
        publish(3, (flags & PID1_FLAG_SATURATED) ? 1 : 0);
    }
    if (!published || ((flags ^ last_flags) & PID1_FLAG_FAULT))
    {
        publish(4, (flags & PID1_FLAG_FAULT) ? 1 : 0);
    }
    last_temperature = temperature;
    last_output = output;
    last_flags = flags;
    published = true;
}

static float plausible(float v, float nominal, float lo, float hi)
{
    return (v != v || v < lo || v > hi) ? nominal : v; // v != v: NaN, a blank EEPROM
}

static void driver_init(uint16_t slot_number, uint8_t* calibration_data)
{
    const calibration_t* c = (const calibration_t*)calibration_data;
    const float n = PID1_NOMINAL_DAC_GAIN;
    slot = slot_number;
    published = false;
    last_uptime = 0;
    calibration[0] = plausible(c->dac_k, n, 0.8f * n, 1.2f * n);
    calibration[1] = plausible(c->rtd_k, 1.0f, 0.9f, 1.1f);
    calibration[2] = plausible(c->rtd_m, 0.0f, -50.0f, 50.0f);
    for (uint8_t i = 0; i < SETTINGS; i++)
    {
        setting_known[i] = false;
    }
    present = coprocessor_present(MODEL_ID);
    if (present)
    {
        restore();
    }

    event_t to = (event_t){.io = true, .type = COLIBRI_EVENT_TYPE_OUTPUT, .slot = slot_number};
    for (uint16_t channel = 1; channel <= SETTINGS; channel++)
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
        poll();
        break;
    case COLIBRI_EVENT_TYPE_OUTPUT:
        if (event.parameter >= 1 && event.parameter <= SETTINGS)
        {
            uint8_t i = (uint8_t)(event.parameter - 1);
            setting_value[i] = (uint32_t)value; // f32 bits, or the bit in bit 0
            setting_known[i] = true;
            if (present)
            {
                write_setting(i);
            }
        }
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
        .event = driver_event,
    };

    return &driver_vmt;
}
