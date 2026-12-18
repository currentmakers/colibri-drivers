/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * Shared code for the RTD modules with MAX31865 converters on the slot SPI:
 * Pt100 (one converter) and Pt1000 (two). A module's driver defines
 *   SENSORS        the number of converters, 1-4
 *   SUB_ADDRESS(i) the slot SPI sub-device of converter i (0-based)
 *   R_REF          the reference resistor in ohms
 *   R_ZERO         the RTD's resistance at 0 °C (100 or 1000)
 *   THREE_WIRE_CHANNEL  1 to offer a "three_wire" output per sensor (the
 *                  Pt100's jumpers select the wiring), 0 for 2-wire only
 * then includes this file.
 *
 * Events (module-descriptor.md):
 *   COLIBRI_EVENT_TYPE_MEASURED_VALUE   1..SENSORS: temperature in °C, f32;
 *                                       not published while the sensor is faulty
 *   COLIBRI_EVENT_TYPE_ALARM_INDICATION 1..SENSORS: sensor fault (open, short,
 *                                       out of range), bit 0
 *   COLIBRI_EVENT_TYPE_OUTPUT           1..SENSORS (only with THREE_WIRE_CHANNEL):
 *                                       bit 0 = 3-wire connection
 *
 * Calibration (EEPROM calibration area, 128 bytes): float k[SENSORS], then
 * float m[SENSORS],
 * applied to the measured resistance, R = k * R_measured + m. A blank EEPROM
 * (0xFF bytes, NaN) or an implausible gain means k = 1, m = 0.
 *
 * The MAX31865 talks SPI mode 1 or 3 only, so the driver switches its slot to
 * mode 1 (Host_API_t.spi_configure). It runs in automatic conversion mode
 * with the 50 Hz filter (one conversion about every 21 ms) and is read on each
 * period event.
 */
#include "colibri-sdk/colibri.h"
#include "colibri-sdk/colibri-io.h"

#if !defined(SENSORS) || SENSORS < 1 || SENSORS > 4
#error "define SENSORS (1-4) before including max31865.c"
#endif

#define REG_CONFIG 0x00
#define REG_RTD_MSB 0x01
#define REG_FAULT_STATUS 0x07
#define WRITE 0x80

#define CONFIG_VBIAS 0x80
#define CONFIG_AUTO 0x40
#define CONFIG_3WIRE 0x10
#define CONFIG_FAULT_CLEAR 0x02
#define CONFIG_50HZ 0x01

/* Callendar-Van Dusen coefficients, IEC 60751. */
#define CVD_A 3.9083e-3f
#define CVD_B -5.775e-7f

typedef union
{
    uint8_t data[128];
    struct
    {
        /* As on the module's wiki page: every gain, then every offset
         * (Pt100: k 0x0080, m 0x0084; Pt1000: k 0x0080/0x0084, m
         * 0x0088/0x008C). */
        float k[SENSORS];
        float m[SENSORS];
    };
} calibration_t;

static const Host_API_t* host = NULL;
static uint16_t slot;
static float gain[SENSORS];
static float offset[SENSORS];
static bool three_wire[SENSORS];
static int8_t faulty[SENSORS]; /* -1 unknown, 0 ok, 1 faulty: publish on change */
static uint8_t tx[3];
static uint8_t rx[3];

static float square_root(float x)
{
    float r;
    __asm__("vsqrt.f32 %0, %1" : "=t"(r) : "t"(x));
    return r;
}

static bool is_nan(float x)
{
    return x != x;
}

static void write_config(uint8_t sensor, uint8_t extra)
{
    uint8_t config = CONFIG_VBIAS | CONFIG_AUTO | CONFIG_50HZ | extra;
    if (three_wire[sensor])
    {
        config |= CONFIG_3WIRE;
    }
    tx[0] = WRITE | REG_CONFIG;
    tx[1] = config;
    host->spi_write(SUB_ADDRESS(sensor), tx, 2);
}

static void publish_float(uint16_t type, uint16_t parameter, float value)
{
    int64_t v = 0;
    __builtin_memcpy(&v, &value, sizeof(value));
    host->publish((event_t){.io = true, .slot = slot, .type = type, .parameter = parameter}, v);
}

static void publish_fault(uint8_t sensor, bool fault)
{
    if (faulty[sensor] == (int8_t)fault)
    {
        return;
    }
    faulty[sensor] = (int8_t)fault;
    host->publish((event_t){.io = true, .slot = slot, .type = COLIBRI_EVENT_TYPE_ALARM_INDICATION,
                            .parameter = (uint16_t)(sensor + 1)},
                  fault ? 1 : 0);
}

/* Temperature in °C from the RTD resistance. */
static float temperature(float r)
{
    float ratio = r / (float)R_ZERO;
    if (ratio >= 1.0f)
    {
        /* T >= 0: the inverse of R = R0 (1 + A T + B T^2), exact. */
        float d = CVD_A * CVD_A - 4.0f * CVD_B * (1.0f - ratio);
        return (-CVD_A + square_root(d)) / (2.0f * CVD_B);
    }
    /*
     * T < 0: a fifth-order fit in the resistance normalised to 100 Ω, within
     * 0.001 °C of Callendar-Van Dusen (with its C term) down to -200 °C.
     */
    float x = ratio * 100.0f;
    float x2 = x * x;
    float x3 = x2 * x;
    float x4 = x3 * x;
    float x5 = x4 * x;
    return -242.02f + 2.2228f * x + 2.5859e-3f * x2 - 4.8260e-6f * x3 - 2.8183e-8f * x4 + 1.5243e-10f * x5;
}

static void read_sensor(uint8_t sensor)
{
    tx[0] = REG_RTD_MSB;
    tx[1] = 0;
    tx[2] = 0;
    if (host->spi_read(SUB_ADDRESS(sensor), tx, rx, 3) != 0)
    {
        return;
    }
    uint16_t code = (uint16_t)(((uint16_t)rx[1] << 8) | rx[2]);
    if ((code & 0x0001) != 0)
    {
        /* Fault bit: read the status for the log, then clear the fault. */
        tx[0] = REG_FAULT_STATUS;
        tx[1] = 0;
        if (host->spi_read(SUB_ADDRESS(sensor), tx, rx, 2) == 0)
        {
            host->log_value("max31865 fault status ", rx[1]);
        }
        write_config(sensor, CONFIG_FAULT_CLEAR);
        publish_fault(sensor, true);
        return;
    }
    code >>= 1;
    if (code == 0 || code == 0x7FFF)
    {
        /* Shorted or open without a fault flag (no thresholds set). */
        publish_fault(sensor, true);
        return;
    }
    float r = (float)code * (float)R_REF / 32768.0f;
    r = r * gain[sensor] + offset[sensor];
    publish_fault(sensor, false);
    publish_float(COLIBRI_EVENT_TYPE_MEASURED_VALUE, (uint16_t)(sensor + 1), temperature(r));
}

static void driver_init(uint16_t slot_number, uint8_t* calibration_data)
{
    slot = slot_number;
    const calibration_t* calibration = (const calibration_t*)calibration_data;
    host->spi_configure(1000000, 1);
    for (uint8_t i = 0; i < SENSORS; i++)
    {
        float k = calibration->k[i];
        float m = calibration->m[i];
        gain[i] = (is_nan(k) || k < 0.9f || k > 1.1f) ? 1.0f : k;
        offset[i] = (is_nan(m) || m < -50.0f || m > 50.0f) ? 0.0f : m;
        three_wire[i] = false;
        faulty[i] = -1;
        write_config(i, CONFIG_FAULT_CLEAR);
    }
#if THREE_WIRE_CHANNEL
    event_t to = (event_t){.io = true, .type = COLIBRI_EVENT_TYPE_OUTPUT, .slot = slot_number};
    for (uint16_t channel = 1; channel <= SENSORS; channel++)
    {
        to.parameter = channel;
        host->subscribe(to);
    }
#endif
}

static void driver_event(event_t event, int64_t value)
{
    switch (event.type)
    {
    case COLIBRI_EVENT_TYPE_TIME_PERIOD:
        for (uint8_t i = 0; i < SENSORS; i++)
        {
            read_sensor(i);
        }
        break;
#if THREE_WIRE_CHANNEL
    case COLIBRI_EVENT_TYPE_OUTPUT:
        if (event.parameter >= 1 && event.parameter <= SENSORS)
        {
            uint8_t i = (uint8_t)(event.parameter - 1);
            three_wire[i] = (value & 1) != 0;
            write_config(i, CONFIG_FAULT_CLEAR);
        }
        break;
#endif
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
