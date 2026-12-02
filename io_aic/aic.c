
#include "colibri-sdk/colibri-io.h"
#include "colibri-sdk/colibri.h"
#include "aic-calibration.h"

#define REG_CONFIG (1)
#define REG_CONVERSION (0)
#define REG_LO_THRESH (2)
#define REG_HI_THRESH (3)

typedef struct
{
    union
    {
        uint16_t value;
        struct
        {
            unsigned int os:1;
            unsigned int mux:3;
            unsigned int pga:3;
            unsigned int mode:1;
            unsigned int dr:3;
            unsigned int comp_mode:1;
            unsigned int comp_pol:1;
            unsigned int comp_lat:1;
            unsigned int comp_que:2;
        };
    };
} aiv_config_t;

static const Host_API_t* host = NULL;

static uint64_t next = 0;
static calibration_t *calibration;
static void* subscription;
static float output[4];
static uint16_t slot;
static uint8_t buffer[10];
static aiv_config_t config_control;

// Keep. We will probably have high/low warnings later.
// static void set_rgb(int color)
// {
//     event_t event = (event_t){.type = COLIBRI_EVENT_TYPE_RGB_INDICATOR};
//     host->publish(event, color);
// }

static void read_adc(const uint8_t channel)
{
    buffer[0] = REG_CONVERSION;
    host->i2c_write(0x48, buffer, 1);
    host->i2c_read(0x48, buffer, 2);
    const uint16_t raw_adc = (buffer[0] << 8) + buffer[1];
    output[channel] = (float) raw_adc * calibration->k[channel] + calibration->m1[channel];
    const event_t event = (event_t){.type = COLIBRI_EVENT_TYPE_MEASURED_VALUE, .parameter = 4-channel};
    int64_t v;
    __builtin_memcpy(&v, &output[channel], 4);   // copy float into a uint64_t
    host->publish(event, v);
}


static void driver_init(uint16_t slot_number, uint8_t *calibration_data)
{
    slot = slot_number;
    calibration = (calibration_t *) calibration_data;
    config_control = (aiv_config_t) {
        .os = 1,
        .mux = 5,   // Select AIN2, which is GND.
        .pga = 1,   // FSR = +/- 4.096 Volt
        .mode = 0,  // Continuous conversion mode
        .dr = 4,    // 128 samples/sec
        .comp_mode = 0, // comp & alert are not used.
        .comp_pol = 0,
        .comp_lat = 0,
        .comp_que = 0,
    };
    buffer[0] = REG_CONFIG;
    buffer[1] = config_control.value >> 8;
    buffer[2] = config_control.value & 0xFF;
    host->i2c_write(0x48, buffer, 3);
    event_t tick_events = {.type = COLIBRI_EVENT_TYPE_TIME_PERIOD, .parameter = 10 };
    subscription = host->subscribe(tick_events);
}

static void driver_event(event_t event, int64_t value)
{
    read_adc(next);
    next = (next + 1) % 4;
}

// The entry point. The linker script places this at the exact start of the binary.
// ReSharper disable once CppUseInternalLinkage
__attribute__((section(".module_entry")))
const Driver_Interface_t* driver_load(const Host_API_t* host_api)
{
    // Save the API pointer so our functions (like tick) can call the host
    host = host_api;

    // Define the VMT mapping our functions
    static const Driver_Interface_t driver_vmt = {
        .initialize= driver_init,
        .event     = driver_event,
    };

    // Return the driver's interface back to the host
    return &driver_vmt;
}
