/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * Co-processor registers of the Colibri RS485U (colibri-manifest/
 * modbus-remote-io.md). See coprocessor.h for the transport.
 *
 * Status registers (read-only):
 *   0x10 + 16*s  segment s (0: port 1, terminals a/b; 1: port 2, c/d):
 *     +0  u8   devices configured
 *     +1  u8   devices online
 *     +2  u16  items configured
 *     +4  u32  transactions
 *     +8  u32  failed transactions (no answer, bad CRC)
 *     +12 u32  Modbus exceptions received
 *
 * Commands (step 2, 2026-12-18). The MCU module writes one command in one I2C
 * write at RS485U_REG_COMMAND:
 *   [seq u8][command u8][segment u8][arguments...]   at most 32 bytes
 * and polls the response at RS485U_REG_RESPONSE until its seq matches:
 *   [seq u8][status i8][length u8][command u8][data: length bytes, at most 124]
 * The response is written as a whole, so a read of the header and the data in
 * one transaction is consistent. seq is the host's to choose (any change).
 * Multi-byte values are little-endian.
 *
 *   CLEAR      -                                  stops the segment, empties its table
 *   SERIAL     baud u32, parity u8 (0 none, 1 odd, 2 even), stop_bits u8 (1, 2),
 *              timeout_ms u16, retries u8, probe_s u16
 *   DEVICE     unit u8, resend_after_min u16      -> device index u8
 *   ITEM       device u8, table u8, group u8, count u8, address u16
 *                                                 -> item index u16
 *   POWER_UP   device u8, table u8, count u8, address u16, words u16[count <= 12]
 *                                                 -> power-up index u16
 *   START      -                                  starts scanning; power-up values go out
 *   WRITE      device u8, table u8, count u8, address u16, words u16[count <= 12]
 *   READ       item u16                           -> count u8, exception u8, read u8, 0,
 *                                                    words u16[count]
 *   CHANGES    -                                  -> online u32 (bit d: device d),
 *                                                    records u8, more u8, then per record:
 *                                                    item u16, count u8, exception u8,
 *                                                    words u16[count]
 * CHANGES returns the items whose values or exception changed since they were
 * last returned, as many as fit (more = 1: call again); READ returns one item
 * at any time. Tables: 0 coils, 1 discrete inputs, 2 input registers, 3
 * holding registers; groups: 0 high, 1 normal, 2 low. Words of coils and
 * discrete inputs are 0 or 1. The configuration order is CLEAR, SERIAL,
 * DEVICE..., ITEM..., POWER_UP..., START.
 */
#ifndef COPROCESSOR_RS485U_H
#define COPROCESSOR_RS485U_H

#define RS485U_SEGMENTS 2
#define RS485U_REG_SEGMENT(s) (0x10 + 16 * (s))
#define RS485U_SEGMENT_DEVICES 0
#define RS485U_SEGMENT_ONLINE 1
#define RS485U_SEGMENT_ITEMS 2
#define RS485U_SEGMENT_TRANSACTIONS 4
#define RS485U_SEGMENT_FAILURES 8
#define RS485U_SEGMENT_EXCEPTIONS 12

#define RS485U_REG_COMMAND 0x40
#define RS485U_COMMAND_MAX 32
#define RS485U_REG_RESPONSE 0x80
#define RS485U_RESPONSE_HEADER 4
#define RS485U_RESPONSE_MAX 124 /* data bytes */

enum rs485u_command {
	RS485U_CLEAR = 1,
	RS485U_SERIAL = 2,
	RS485U_DEVICE = 3,
	RS485U_ITEM = 4,
	RS485U_POWER_UP = 5,
	RS485U_START = 6,
	RS485U_WRITE = 7,
	RS485U_READ = 8,
	RS485U_CHANGES = 9,
};

enum rs485u_status {
	RS485U_OK = 0,
	RS485U_E_ARGUMENT = -1, /* bad argument, or the table is full */
	RS485U_E_BUSY = -2,     /* the write queue is full: try again */
	RS485U_E_COMMAND = -3,  /* unknown command */
	RS485U_E_SEGMENT = -4,  /* no such segment */
	RS485U_E_SERIAL = -5,   /* the serial line could not be set */
};

#define RS485U_WRITE_MAX_WORDS 12

#endif
