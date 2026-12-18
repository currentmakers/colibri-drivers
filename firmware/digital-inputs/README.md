# Digital-input co-processor firmware

For Colibri DII (`-b colibri_dii`, 2 inputs) and DIU (`-b colibri_diu`, 4 inputs): the board's
`zephyr,user` `input-gpios` give the inputs and their polarity. The register map is
`include/coprocessor/digital-inputs.h`; the host driver is `io_dii` / `io_diu`.

```bash
west build -p -b colibri_dii colibri-drivers/firmware/digital-inputs
west flash -r stm32cubeprogrammer   # SWD on the test rig
```

Each edge is an interrupt (EXTI), time-stamped with the cycle counter (48 MHz). An activation
counts a pulse and closes a period. The M0+ spends a few microseconds per edge, so four inputs at
the descriptor's 10 kHz maximum (80 000 edges per second) take a large share of the CPU; the DII's
opto-couplers limit it to a few kHz anyway. Contact bounce is counted as pulses: there is no
debounce filter yet.
