# SocketCAN examples

From the repository root, build all four programs with CMake 3.15+, a C++17 compiler and `nnvg` or `uv`. Set `DSDL_DIR` to the directory containing the two checkouts `public_regulated_data_types` and `voltbro`. The latter contains the `voltbro/` namespace.

```sh
cmake -S examples/Linux -B build/linux -DDSDL_DIR="$PWD/../cyphal_types"
cmake --build build/linux -j
```

## Try two processes without hardware

Start `./build/linux/echo_server vcan0` on an active virtual CAN interface. In another terminal run the following commands.

```sh
./build/linux/simple_echo vcan0
./build/linux/service_echo vcan0
```

The first echoes a Natural32 value on subjects 5000 and 5001. The second calls Echo on service 101 with `CyphalAsync`. Stop the server with Ctrl+C.

## Try a board

Use the [Arduino sketch](../Arduino/README.md) with the same name as the client. Pass the SocketCAN interface as the first argument, for example `./build/linux/full_example can0`. The clients default to `vcan1.3`, use node 42 and wait up to five seconds per operation. The board and the Linux server both use node 2. Run only one of them per bus.

`full_example` needs the full sketch with telemetry enabled. It sends 777 on subject 5000, receives telemetry on 5001 and 5100, calls Echo, writes `control.gain` to 2.0 and reads `natural32.last`. Use a test node where this write is intended.
