# STM32G4 HAL message echo

Add [simple_echo.cpp](simple_echo.cpp) to a C++17 STM32G4 project with HAL FDCAN enabled, `STM32G4` defined, and the public regulated types generated. This example uses the heap.

Configure CAN FD, route extended frames to RX FIFO 0 and start FDCAN. Call `run_echo(&hfdcan1, config)` from C++ with a `UtilityConfig` containing a monotonic microsecond clock and an error handler. The function runs continuously. Node 2 echoes Natural32 from subject 5000 to 5001.

Run the [Linux simple_echo client](../Linux/README.md) on the same bus with matching bit rates.
