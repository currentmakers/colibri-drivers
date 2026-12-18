# STM32C071 co-processor firmware

Zephyr applications for the I/O modules whose work needs its own MCU (timing, independence from
the host): the boards are `colibri_dii`, `colibri_diu`, `colibri_pid1` and `colibri_rs485u` in
`zephyr-cm/boards/currentmakers/colibri_io_c071/`.

| Directory | Modules | Host driver |
|---|---|---|
| `digital-inputs/` | DII, DIU | `io_dii`, `io_diu` (`common/digital-inputs.c`) |
| `pid1/` | PID1 | `io_pid1` |
| `rs485u/` | RS485U | (step 3: colibri-runtime loads the site descriptor) |

`common/` holds what they share: the slot-I2C register file (`registers.c`), the watchdog, and
the PID core (`pid.c`: hakkas' `process/PID` ported, decided 2026-12-18; it must stay identical to the
block, which `tests/compare_hakkas.c` checks; `tests/test_pid.c` is its unit test).

The protocol between the host driver and the co-processor is in `../include/coprocessor/`: an I2C
target at 0x28 with a byte register pointer. Both ends are built from this repository and ship
together on the module, so it is not part of the Colibri SDK.

```bash
west build -p -b colibri_dii  colibri-drivers/firmware/digital-inputs
west build -p -b colibri_diu  colibri-drivers/firmware/digital-inputs
west build -p -b colibri_pid1 colibri-drivers/firmware/pid1
cc -std=c11 -Wall -Wextra -Icolibri-drivers/firmware/common \
   colibri-drivers/firmware/common/tests/test_pid.c colibri-drivers/firmware/common/pid.c -lm && ./a.out
```

Flashing is over SWD (slot pins 22/32), which only the test rig reaches. The EEPROM layout's
co-MCU vendor area (0x10000, 64 kB) could hold the firmware image for an update from the host
later; there is no bootloader for that yet.
