/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * The protocol between an I/O module's host driver (the position-independent
 * driver in the module's EEPROM, running on the MCU module) and the module's
 * STM32C071 co-processor (colibri-drivers/firmware/). It is internal to a
 * module type: both ends are built from this repository and ship together on
 * the module, so it is not part of the Colibri SDK.
 *
 * Transport: the slot I2C, co-processor = target at COPROCESSOR_I2C_ADDRESS
 * (decided 2026-12-18 for now; the slot SPI, PA4-PA7 on the C071, is meant to
 * become the primary transport eventually, with the same register map).
 * The bus is shared with the module EEPROM (0x50/0x51, 0x58/0x59 ID page)
 * and, upstream of the carrier's mux, the TCA9548A (0x70) and on Colibri 8
 * rev C the carrier EEPROM (0x52/0x53).
 *
 *   write: START addr+W reg data... STOP    writes data at reg, reg+1, ...
 *   read:  START addr+W reg  RESTART addr+R data... STOP  (or a plain read,
 *          which continues from the last register pointer)
 *
 * Registers are bytes 0x00-0xFF; multi-byte values are little-endian, floats
 * IEEE 754 single precision. A read returns a snapshot of the whole register
 * file taken when the read starts, so a multi-byte value read in one
 * transaction is never torn. A write takes effect after its STOP, in the
 * co-processor's main loop; a write to a read-only register is ignored.
 *
 * Common registers (every co-processor):
 *   0x00 u8  protocol version (COPROCESSOR_PROTOCOL_VERSION)
 *   0x01 u8  reserved, 0
 *   0x02 u16 module model ID (the EEPROM's vendor_model_id: DII 4, DIU 6,
 *            PID1 9, RS485U 12)
 *   0x04 u16 firmware version, major << 8 | minor
 *   0x06 u16 status: bit 0 = running
 *   0x08 u32 uptime in milliseconds
 * Module registers start at 0x10 (digital-inputs.h, pid1.h).
 */
#ifndef COPROCESSOR_H
#define COPROCESSOR_H

#define COPROCESSOR_I2C_ADDRESS 0x28
#define COPROCESSOR_PROTOCOL_VERSION 1

#define COPROCESSOR_REG_PROTOCOL 0x00
#define COPROCESSOR_REG_MODEL 0x02
#define COPROCESSOR_REG_FIRMWARE 0x04
#define COPROCESSOR_REG_STATUS 0x06
#define COPROCESSOR_REG_UPTIME 0x08
#define COPROCESSOR_REG_MODULE 0x10

#define COPROCESSOR_STATUS_RUNNING 0x0001

#endif
