# Colibri PID1 co-processor firmware

`-b colibri_pid1`. The regulator runs here, every `sample_ms`, on the Pt1000 temperature
(MAX31865 on SPI2) and drives the 0–10 V output (MCP4725 on I2C2). The host driver (`io_pid1`)
only forwards the module's output channels to the settings registers and publishes the
measurements (`include/coprocessor/pid1.h`). If the host stops, the regulator keeps running.

The PID is `../common/pid.c`, hakkas' `process/PID` (03 §6.1) ported: the same regulator as the
block, checked step for step against it by `../common/tests/compare_hakkas.c`. A new measurement or
setting is the block's input change (P recomputed at once), `sample_ms` its timer.

```bash
west build -p -b colibri_pid1 colibri-drivers/firmware/pid1
west flash -r stm32cubeprogrammer   # SWD on the test rig
```

Behaviour:
- After power-up: manual, output 0 V, no sampling. The MCP4725's power-on value (its EEPROM) is
  set to 0 once, as the AQV driver does.
- Equal `min` and `max` mean no limits, which leaves the DAC's own 0–10.49 V. Limits are always
  kept inside that range, so conditional integration and `saturated` see the real end of the
  output (the one difference from the block, whose "no limits" is unbounded).
- A sensor fault (open or short, MAX31865 fault bit, code 0 or 0x7FFF) makes the measurement NaN,
  which the regulator treats as the block treats a non-finite input: the output holds, the
  integral does not move, and the derivative restarts when the sensor reads again.
- Not used yet: the read-back of the output terminal on PA2 (ADC). It could detect a shorted or
  overloaded output.
