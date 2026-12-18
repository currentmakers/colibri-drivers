/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * Host-driver side of the co-processor protocol (include/coprocessor/
 * coprocessor.h), included by the drivers of modules with an STM32C071.
 * Requires `host` (const Host_API_t*) to be declared before inclusion.
 */
#include "coprocessor/coprocessor.h"

static uint8_t link_buffer[40];

/* Reads length bytes from reg: a pointer write, then a read (the co-processor
 * continues from the pointer). 0 on success. */
static int32_t coprocessor_read(uint8_t reg, uint8_t* data, uint16_t length)
{
    link_buffer[0] = reg;
    if (host->i2c_write(COPROCESSOR_I2C_ADDRESS, link_buffer, 1) != 0)
    {
        return -1;
    }
    return host->i2c_read(COPROCESSOR_I2C_ADDRESS, data, length);
}

/* Writes length bytes (at most 32) at reg. 0 on success. */
static int32_t coprocessor_write(uint8_t reg, const void* data, uint16_t length)
{
    if (length > sizeof(link_buffer) - 1)
    {
        return -1;
    }
    link_buffer[0] = reg;
    __builtin_memcpy(&link_buffer[1], data, length);
    return host->i2c_write(COPROCESSOR_I2C_ADDRESS, link_buffer, (uint16_t)(length + 1));
}

static uint32_t get_u32(const uint8_t* p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static float get_f32(const uint8_t* p)
{
    uint32_t bits = get_u32(p);
    float v;
    __builtin_memcpy(&v, &bits, sizeof(v));
    return v;
}

/* Checks the co-processor answers with the expected model and protocol. */
static bool coprocessor_present(uint16_t model)
{
    uint8_t id[4];
    if (coprocessor_read(COPROCESSOR_REG_PROTOCOL, id, sizeof(id)) != 0)
    {
        host->log("co-processor not answering");
        return false;
    }
    uint16_t found = (uint16_t)(id[2] | id[3] << 8);
    if (id[0] != COPROCESSOR_PROTOCOL_VERSION || found != model)
    {
        host->log_value("co-processor protocol ", id[0]);
        host->log_value("co-processor model ", found);
        return false;
    }
    return true;
}
