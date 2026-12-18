/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * Host driver of the digital-input modules with an STM32C071 co-processor
 * (colibri-drivers/firmware/digital-inputs): Colibri DII and DIU. Requires
 * INPUTS (1-4) and MODEL_ID before inclusion.
 *
 * Every period (80 ms on Colibri 8) it reads the inputs' registers in one
 * transaction (include/coprocessor/digital-inputs.h) and publishes what
 * changed, as the module descriptor's channels say:
 *   di    MEASURED_VALUE  1..INPUTS   bit
 *   freq  MEASURED_VALUE 11..         f32, Hz
 *   duty  MEASURED_VALUE 21..         f32, %
 *   count COUNTER         1..         u32
 */
#include "colibri-sdk/colibri-io.h"
#include "colibri-sdk/colibri.h"
#include "coprocessor/digital-inputs.h"

static const Host_API_t* host = NULL;

#include "coprocessor-link.c"

#define FREQUENCY_BASE 11
#define DUTY_BASE 21

static uint16_t slot;
static bool present;
static bool published; /* the first values went out */
static uint8_t data[DI_INPUT_SIZE * INPUTS];
static uint8_t last_state[INPUTS];
static uint32_t last_count[INPUTS];
static uint32_t last_frequency[INPUTS]; /* the f32 bit patterns */
static uint32_t last_duty[INPUTS];

static void publish(uint8_t type, uint16_t parameter, int64_t value)
{
    host->publish((event_t){.io = true, .slot = (uint8_t)slot, .type = type, .parameter = parameter},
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
    }
    if (coprocessor_read(DI_REG_INPUT(0), data, sizeof(data)) != 0)
    {
        return;
    }
    for (uint8_t i = 0; i < INPUTS; i++)
    {
        const uint8_t* in = &data[DI_INPUT_SIZE * i];
        uint16_t channel = (uint16_t)(i + 1);
        uint8_t state = in[DI_INPUT_STATE] ? 1 : 0;
        uint32_t count = get_u32(&in[DI_INPUT_COUNT]);
        uint32_t frequency = get_u32(&in[DI_INPUT_FREQUENCY]);
        uint32_t duty = get_u32(&in[DI_INPUT_DUTY]);
        if (!published || state != last_state[i])
        {
            publish(COLIBRI_EVENT_TYPE_MEASURED_VALUE, channel, state);
        }
        if (!published || frequency != last_frequency[i])
        {
            publish(COLIBRI_EVENT_TYPE_MEASURED_VALUE, (uint16_t)(FREQUENCY_BASE + i), frequency);
        }
        if (!published || duty != last_duty[i])
        {
            publish(COLIBRI_EVENT_TYPE_MEASURED_VALUE, (uint16_t)(DUTY_BASE + i), duty);
        }
        if (!published || count != last_count[i])
        {
            publish(COLIBRI_EVENT_TYPE_COUNTER, channel, count);
        }
        last_state[i] = state;
        last_count[i] = count;
        last_frequency[i] = frequency;
        last_duty[i] = duty;
    }
    published = true;
}

static void driver_init(uint16_t slot_number, uint8_t* calibration_data)
{
    (void)calibration_data;
    slot = slot_number;
    published = false;
    present = coprocessor_present(MODEL_ID);
}

static void driver_event(event_t event, int64_t value)
{
    (void)value;
    if (event.type == COLIBRI_EVENT_TYPE_TIME_PERIOD)
    {
        poll();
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
