# Arduino sketches for VBCore G4

Install STM32duino and VBCoreG4_arduino_system. From the libcxxcanard root, run

```sh
arduino-cli compile -b STMicroelectronics:stm32:GenG4:pnum=GENERIC_G474RETX --library "$PWD" examples/Arduino/simple_echo
```

Change the last directory name to select a different sketch. All sketches use node 2 and a serial speed of 115200 baud.

- `simple_echo` echoes Natural32 from subject 5000 to 5001.
- `service_echo` answers Echo requests on service 101.
- `full_example` adds telemetry on subjects 5001 and 5100 to the Echo service. Write `telemetry.enabled` and `control.gain` or read `natural32.last` for the latest value received on 5000.

Test each sketch with the [matching Linux client](../Linux/README.md).
