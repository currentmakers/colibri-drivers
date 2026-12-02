
#include "colibri-sdk/colibri-io.h"
#include "colibri-sdk/colibri.h"
#include "aiv-calibration.h"

#define REG_CONFIG (1)
#define REG_CONVERSION (0)
#define REG_LO_THRESH (2)
#define REG_HI_THRESH (3)

typedef struct
{
    union
    {
        uint16_t value;
        // Declared LSB-first (reverse of the ADS1115 datasheet's MSB-first
        // register picture) because both GCC and Clang on this
        // little-endian target allocate the first-declared bitfield member
        // at bit 0, working upward -- not top-down as the datasheet reads.
        // Verified against the actual (cross-)compiler: previously
        // declared MSB-first, os (meant to be bit 15) landed on bit 0.
        struct
        {
            unsigned int comp_que:2;   // bits 1:0
            unsigned int comp_lat:1;   // bit 2
            unsigned int comp_pol:1;   // bit 3
            unsigned int comp_mode:1;  // bit 4
            unsigned int dr:3;         // bits 7:5
            unsigned int mode:1;       // bit 8
            unsigned int pga:3;        // bits 11:9
            unsigned int mux:3;        // bits 14:12
            unsigned int os:1;         // bit 15
        };
    };
} aiv_config_t;

static const Host_API_t* host = NULL;

// Channel whose MUX is currently selected on the ADS1115 -- i.e. the one
// that will be *read* on the next driver_event() call, not the one being
// switched to right now. See the pipelining note on set_mux() below.
static uint8_t current = 0;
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

// Single-ended AINx per the ADS1115 MUX encoding: 100/101/110/111 = AIN0..AIN3
// vs GND. calibration_t's k[]/m[] index the same way (0=AIN0, ... 3=AIN3).
static void set_mux(const uint8_t channel)
{
    config_control.os = 1;
    config_control.mux = 4 + channel;
    buffer[0] = REG_CONFIG;
    buffer[1] = config_control.value >> 8;
    buffer[2] = config_control.value & 0xFF;
    const int32_t rc = host->i2c_write(0x48, buffer, 3);
    if (rc != 0)
        host->log_value("set_mux: i2c_write FAILED rc=", rc);
}

static void read_adc(const uint8_t channel)
{
    buffer[0] = REG_CONVERSION;
    int32_t rc = host->i2c_write(0x48, buffer, 1);
    if (rc != 0)
    {
        host->log_value("read_adc: select-register i2c_write FAILED rc=", rc);
        return;
    }
    rc = host->i2c_read(0x48, buffer, 2);
    if (rc != 0)
    {
        host->log_value("read_adc: i2c_read FAILED rc=", rc);
        return;
    }
    const uint16_t raw_adc = (buffer[0] << 8) + buffer[1];
    output[channel] = (float) raw_adc * calibration->k[channel] + calibration->m[channel];
    const event_t event = (event_t){.type = COLIBRI_EVENT_TYPE_MEASURED_VALUE, .parameter = 4-channel}; // here we swap the internal channels to IN1=1, IN2=2, GND=3, 3V3=4
    int64_t v = 0;
    __builtin_memcpy(&v, &output[channel], 4);   // copy float into a uint64_t
    host->log_value("read_adc: ", raw_adc);
    host->publish(event, v);
}


static void driver_init(uint16_t slot_number, uint8_t *calibration_data)
{
    slot = slot_number;
    calibration = (calibration_t *) calibration_data;
    config_control = (aiv_config_t) {
        .os = 1,
        .mux = 4,   // AIN0, overwritten per-channel by set_mux() below.
        .pga = 1,   // FSR = +/- 4.096 Volt
        .mode = 0,  // Continuous conversion mode
        .dr = 4,    // 128 samples/sec
        .comp_mode = 0, // comp & alert are not used.
        .comp_pol = 0,
        .comp_lat = 0,
        .comp_que = 0,
    };
    current = 0;
    set_mux(current);
}

static void driver_event(event_t event, int64_t value)
{
    // We need a full conversion cycle (~7.8ms at 128 SPS) to
    // settle onto a new MUX selection before REG_CONVERSION reflects it --
    // reading right after switching would return the previous channel's
    // stale sample. So this is pipelined one tick deep: read the channel
    // whose MUX was set on the *previous* call (which has had a full
    // inter-tick period, well over 7.8ms, to settle), then switch the MUX
    // to the next channel so it's ready by the following call.
    read_adc(current);
    current = (current + 1) % 4;
    set_mux(current);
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
