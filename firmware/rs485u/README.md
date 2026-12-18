# Colibri RS485U co-processor firmware

`-b colibri_rs485u`. A Modbus RTU master on each of the module's two RS-485 ports, scanning
third-party remote I/O (Advantech ADAM, Eastron meters, the controllers of chillers and AHUs) as
the site descriptor says. The design is `colibri-manifest/modbus-remote-io.md`.

```bash
west build -p -b colibri_rs485u colibri-drivers/firmware/rs485u                     # normal
west build -p -b colibri_rs485u colibri-drivers/firmware/rs485u -- -DRS485U_BENCH=ON # bench table
cd colibri-drivers/firmware/rs485u/tests
cc -std=c11 -Wall -Wextra -I../src test_scan.c ../src/scan.c && ./a.out
cc -std=c11 -Wall -Wextra -I../src -I../../../include test_proto.c ../src/proto.c ../src/scan.c && ./a.out
```

| File | What |
|---|---|
| `src/scan.c` | the scheduler, portable C: what goes on the bus next, retries, offline and probing, power-up values, the write queue, changed values |
| `src/segment.c` | one thread per port: the scheduler over Zephyr's Modbus RTU client (`subsys/modbus`) |
| `src/proto.c` | the command protocol, portable C: the MCU module's commands applied to the schedulers |
| `src/main.c` | start-up, status registers, commands in and responses out, watchdog |
| `tests/test_scan.c` | the scheduler against simulated Modbus devices |
| `tests/test_proto.c` | the protocol as the MCU module uses it, with the scheduler running |
| `boards/colibri_rs485u.overlay` | the two Modbus interfaces (`modbus0` on port 1, `modbus1` on port 2) |

The co-processor knows registers and bits, not variables. The MCU module resolves the equipment and
site descriptors into a scan table of devices, read items (consecutive registers merged into one
request), power-up writes and scan groups, and decodes the raw values it gets back.

Scheduling, as decided:
- reads: the whole high list, then the next normal item, and each time the normal list has wrapped,
  the next low item;
- writes from the host jump the queue; a newer value for a pending write replaces it;
- power-up values go out when the Colibri starts, and again when a device answers after failing
  for longer than its resend time (minutes, from the site descriptor). They go before any other
  write to that device;
- a failed transaction is retried once, then the device is offline. Its items are skipped, but a
  probe goes out every 10 s, and a pending write or power-up write can be that probe;
- a Modbus exception is an answer: the device stays online, and the item keeps the exception code.

The MCU module talks to it with the commands in `include/coprocessor/rs485u.h`: one command per
I2C write at 0x40, a response window at 0x80 that it polls until the sequence number matches.
Commands set the serial line, load devices, read items and power-up values, start the scan,
queue writes, read an item, and collect the changed items with their values (as many as fit in
124 bytes, with a "more" flag). One read item is at most 56 registers, so it always fits.

Status (2026-12-18): steps 1 and 2 done: the masters, the scheduler and the command protocol,
tested on a PC. `-DRS485U_BENCH=ON` builds in a small table for bench tests without an MCU module
(port 1, unit 1). Not yet run on hardware or on a real bus; the MCU module side is step 3. There is no console: PA0/PA1, the test-rig UART on the other
modules, are port 1. Writes use the single-item function codes (05, 06) for one coil or register
and the multiple ones (15, 16) otherwise. Some equipment accepts only 16; the equipment descriptor
will need a flag for that.

RAM: 20.1 of 24 KB, of which the two scan tables are 9.4 KB (`SCAN_MAX_*` in `scan.h`: 32 devices,
128 read items, 512 value words, 48 power-up writes and 16 queued writes per port). Flash: 44.5 of
128 KB. The watchdog is 5 s (a SERIAL command may wait for a transaction with a 2 s timeout).
