# libcxxcanard

`libcxxcanard` is a small C++17 wrapper around
[libcanard](https://github.com/OpenCyphal/libcanard). It keeps the transport
model close to libcanard, while hiding repetitive serialization, subscription,
and provider setup code.

The current high-level API is:

- `CyphalInterface` owns the CAN provider, allocator, queues, and subscriptions.
- `EmbeddedCyphal` derives from `CyphalInterface`; `ArduinoCyphal` derives from `EmbeddedCyphal`.
- `make_cyphal<T>(...)` constructs an embedded node with shared ownership and `shared_from_this()` support.
- `AbstractSubscription<T>` supports class-style handlers.
- `subscribe(port, callback)` and `subscribe(port, kind, callback)` are available for callback-style handlers.
- `cyphal_common_types.hpp` provides short aliases such as `UInt32`, `Float32`, `CyphalString`, `Bytes`, and `Empty`.
  Non-Arduino builds also expose `String` as an alias for `CyphalString`; Arduino keeps its own `String`.

Install Doxygen, then build the [user guide](docs/index.rst) in a virtual environment with `python -m pip install -r docs/requirements.txt && make docs`. Open `docs/_build/html/index.html`.

## Platform Notes

### Arduino

Arduino uses the bundled library in `src/`. Run `make arduino-check` to check whether repacking would change any files in `src/`. The check leaves the working tree untouched. Run `make arduino-pack` to update the package. The previous name `make arduino-lib` still works.

Open the sketches from [examples/Arduino](examples/Arduino/README.md). The
minimal path is:

```cpp
#include <VBCoreG4_arduino_system.h>
#include <cyphal.h>
#include <cyphal_common_types.hpp>

CanFD canfd;
std::shared_ptr<ArduinoCyphal<>> cyphal;

void setup() {
    SystemClock_Config();
    canfd.init();
    canfd.write_default_params();
    canfd.apply_config();

    cyphal = make_cyphal<ArduinoCyphal<>>(
        canfd.get_hfdcan(),
        42,
        "org.example.node"
    );
    cyphal->begin();
}

void loop() {
    cyphal->cyphal_loop();
}
```

### Linux / CMake

Linux uses SocketCAN through `cyphal/providers/LinuxCAN.h`. The examples in
[examples/Linux](examples/Linux/README.md) are regular CMake executables and
show how to include `libcxxcanard` and project DSDL repositories.

Required tools:

- CMake with C++17 compiler.
- `nnvg` or `uv` for Nunavut code generation.
- SocketCAN interface, for example `vcan1.3` or `can0`.

Typical CMake shape:

```cmake
find_package(Threads REQUIRED)

add_subdirectory(libcxxcanard)
include(libcxxcanard/examples/cyphal_types.cmake)

add_executable(app main.cpp)
target_link_libraries(app PRIVATE libcxxcanard Threads::Threads)
target_include_directories(app PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/libcxxcanard
    ${CMAKE_CURRENT_SOURCE_DIR}/libcxxcanard/libs
)
cyphal_add_dsdl_types(app
    TYPE_REPOS
        ${CMAKE_CURRENT_SOURCE_DIR}/cyphal_types/public_regulated_data_types
        ${CMAKE_CURRENT_SOURCE_DIR}/cyphal_types/voltbro
)
```

### STM32 HAL

See the [STM32G4 message echo](examples/STM32HAL/README.md) using `G4CAN`.

## Callback-Style Subscribe

`subscribe(port, callback)` subscribes to messages. The payload type is inferred
from the callback argument.

```cpp
cyphal->subscribe(5000, [](const UInt32& msg, CanardRxTransfer*) {
    Serial.println(msg.value);
});
```

For services or non-message transfers, pass the kind explicitly:

```cpp
using EchoRequest = voltbro_echo_echo_service_Request_1_0;
using EchoResponse = voltbro_echo_echo_service_Response_1_0;

cyphal->subscribe(101, CanardTransferKindRequest,
    [&](const EchoRequest& request, CanardRxTransfer* transfer) {
        EchoResponse response{};
        response.pong = request.ping;
        cyphal->send_response(&response, transfer);
    }
);
```

If type deduction is not possible, pass the payload type:

```cpp
cyphal->subscribe<UInt32>(5000, my_callable);
```

## Class-Style Subscribe

Class-style subscriptions are still useful when the handler owns state or is
part of a larger node class.

```cpp
class UInt32Sub : public AbstractSubscription<UInt32> {
public:
    explicit UInt32Sub(InterfacePtr interface)
        : AbstractSubscription<UInt32>(interface, 5000) {}

private:
    void handler(const UInt32& msg, CanardRxTransfer*) override {
        Serial.println(msg.value);
    }
};

class AppCyphal : public ArduinoCyphal<> {
public:
    using ArduinoCyphal<>::ArduinoCyphal;

private:
    UInt32Sub* sub = nullptr;

    void setup_subscriptions() override {
        ArduinoCyphal<>::setup_subscriptions();
        sub = new UInt32Sub(shared_from_this());
    }
};
```

## Sending Transfers

Messages use broadcast destination and a transfer-ID per subject:

```cpp
static CanardTransferID transfer_id = 0;

UInt32 msg{};
msg.value = 123;
cyphal->send_msg(&msg, 5000, &transfer_id);
```

Requests need a remote node-ID:

```cpp
using EchoRequest = voltbro_echo_echo_service_Request_1_0;

static CanardTransferID transfer_id = 0;

EchoRequest request{};
fill_string(request.ping, "ping");
cyphal->send_request(&request, 101, &transfer_id, target_node_id);
```

Responses reuse metadata from the incoming request:

```cpp
using EchoRequest = voltbro_echo_echo_service_Request_1_0;
using EchoResponse = voltbro_echo_echo_service_Response_1_0;

void on_echo_request(const EchoRequest& request, CanardRxTransfer* transfer) {
    EchoResponse response{};
    response.pong = request.ping;
    cyphal->send_response(&response, transfer);
}
```

## Examples

- [Arduino examples](examples/Arduino/README.md): minimal message echo, minimal service echo, and full embedded node.
- [Linux examples](examples/Linux/README.md): SocketCAN peers that talk to the Arduino sketches.
- [STM32 HAL examples](examples/STM32HAL/README.md): message echo with STM32G4 HAL.

## Bounded transport servicing

The provider exposes these servicing operations. `CyphalInterface` forwards
`process_canard_rx`, `process_canard_tx`, and `update_fdcan_status` to its provider.

| Operation | Contract |
| --- | --- |
| `process_canard_rx(bool all = true)` | Poll RX and dispatch completed transfers to subscription handlers. `false` consumes at most one CAN frame; a multi-frame transfer needs multiple calls. |
| `process_canard_tx(bool all = true)` | Process the TX queue. `false` handles at most one queue item, including an expired item. Processing returns when the provider cannot accept a frame; unexpired queued frames remain pending. |
| `update_fdcan_status()` | Update provider status and invoke its configured error handling. Providers without a hardware status operation implement a no-op. |
| `can_loop(bool no_tx = false)` | Service RX and, unless `no_tx` is set, TX. G4CAN also updates FDCAN status. |
| Protected `accept_rx_frame(const CanardFrame&)` | Submit an acquired CAN frame to libcanard, perform transfer reassembly and dispatch completed transfers. |

For a bounded main-loop pass, call RX with `false`, perform application reporting,
call TX with `false`, then update provider status. One RX frame may complete a
transfer and run its handler; frame count does not bound the handler's duration.

## Experimental async API

Include [cyphal/async_api.hpp](cyphal/async_api.hpp). The extension uses the C++17 standard library and **dynamic memory**. **It is excluded from the Arduino package.**

```cpp
#include <cyphal/async_api.hpp>
#include <cyphal/providers/LinuxCAN.h>
#include <cyphal/allocators/o1/o1_allocator.h>
using namespace std::chrono_literals;

auto bus = CyphalAsync::create_heap<LinuxCAN, O1Allocator>(33, "vcan0", 256, DEFAULT_CONFIG);
bus->start_threads();

auto write = bus->write_register(9, "motor.gain", 1.25f, 100ms);

bus->read_register<float>(9, "motor.gain", 100ms).then(
    [](auto value, RequestStatus status) {
        if (value) {
            // do something with value
        }
        else {
            // process error
        }
    });
```

`CyphalAsync` derives from `CyphalInterface`. Choose one mode. The two modes with background threads are available on Linux.

| Mode | What to call | Where continuations run |
| --- | --- | --- |
| Manual | Call `bus->loop()` in a loop | On the calling thread after RX and TX |
| Automatic | Call `bus->start_threads()` once | On a dedicated thread |
| External event loop (e.g. ROS) | Call `bus->start_threads(50, AsyncDispatch::Manual)` once, then call `bus->poll()` regularly | On the thread calling `poll()` |

The first argument of `start_threads` sets the TX delay in microseconds. Start and stop the workers from the same control thread. Calling `stop_all_threads()` from that thread waits for the workers to finish. You can then change modes. Deadlines continue to run while the workers are stopped.

Use `bus->call_service(node, port, request, timeout)` for a service request. If the DSDL defines a fixed port, you can omit the port argument. The generator determines the response type automatically. To access the `_mutable` and `persistent` flags, pass a `RegisterAccessRequest` to `call_service()`. The `read_register` and `write_register` methods return the actual register value and support `bool`, `float`, `int32_t`, `uint32_t` and `std::string`.

`future.get()` waits until the request deadline and returns `std::optional<T>`. `wait_for()` limits the time spent waiting. You can also use `ready()`, `status()` and `cancel()`. In manual mode, call `bus->loop()` until the result is ready. Blocking that thread in `get()` prevents it from sending the request and receiving the response.

Each request supports one `.then()` callback or, with C++20, `co_await`. The callback receives a value in `std::optional` and optionally a status. Prevent concurrent destruction and resumption of a coroutine. For example, stop the dispatcher before destroying a suspended coroutine. The application defines the task type and manages its lifetime.

You can submit up to 32 requests per (port, node) pair. They run in order, and queue time counts toward the timeout. **Cancellation cannot recall a request already sent.** If a write times out, read the register before retrying.

`Busy` indicates a reserved port, a full queue or a temporarily unavailable transfer ID. `TransportError` indicates a serialization or TX enqueue failure. Destroying the client marks pending requests as `Cancelled` and discards undispatched callbacks. To run those callbacks, call `cancel()` and let the dispatcher process the cancellation before destroying the client.

After an in-flight request times out or is cancelled, the library reserves its transfer ID. The first late response releases the ID without invoking the handler again. If the reply is lost, the reservation expires 2 s after the original deadline and is cleared when the session is next serviced. While the counter points to a reserved ID, requests for that pair return `Busy`. The counter never skips an ID. Once an ID is reused, an old duplicate is indistinguishable from a new response.

<details>
<summary>More examples</summary>

Each example starts with a fresh `bus` created with `create_heap` as shown above. The example selects the mode.

**Echo in manual mode**

Include `<voltbro/echo/echo_service_1_0.hpp>`. The service on node 9 uses port 101. Each `loop()` call services both the transport and asynchronous requests.

```cpp
voltbro_echo_echo_service_Request_1_0 request{};
std::memcpy(request.ping.value.elements, "ping", 4);
request.ping.value.count = 4;

auto echo = bus->call_service(9, 101, request, 100ms);
while (!echo.ready()) {
    bus->loop();
}
if (auto reply = echo.get()) {
    std::string pong(reinterpret_cast<const char*>(reply->pong.value.elements),
                     reply->pong.value.count);
}
```

**Limiting the wait and cancelling a request**

The request may still be pending after 20 ms. Cancel it explicitly if you no longer need the result. `cancel()` returns `false` if the request has already finished.

```cpp
bus->start_threads();
auto gain = bus->read_register<float>(9, "motor.gain", 100ms);
if (gain.wait_for(20ms) == std::future_status::timeout) {
    gain.cancel();
}
auto status = gain.status();
auto value = gain.get();
```

**Reading register flags**

An empty `value` requests a read. The DSDL defines port 384 for `uavcan.register.Access`. A missing register produces a response with an empty value variant.

```cpp
bus->start_threads();
RegisterAccessRequest request{};
constexpr char name[] = "motor.gain";
request.name.name.count = sizeof(name) - 1;
std::memcpy(request.name.name.elements, name, request.name.name.count);

auto access = bus->call_service(9, request, 100ms);
if (auto reply = access.get(); reply && reply->value._tag_ != REGISTER_EMPTY_TAG) {
    bool writable = reply->_mutable;
    bool persistent = reply->persistent;
}
```

**Dispatching from an external event loop**

RX and TX run in the background. Invoke `on_tick` from an application timer. The callback runs on the same thread as `on_tick`.

```cpp
bus->start_threads(50, AsyncDispatch::Manual);
bus->read_register<bool>(9, "motor.enabled", 100ms).then(
    [](std::optional<bool> enabled, RequestStatus status) {
        if (enabled.has_value()) {
            // *enabled can be false.
        }
    });
auto on_tick = [bus] { bus->poll(); };
```

**Sequential requests with co_await (C++20)**

Call `bus->start_threads()` before invoking the function. This example uses the `Task` type from the [test](tests/async/test.cpp). Keep the returned object alive until the coroutine finishes. The second request runs only if the read succeeds.

```cpp
Task update_gain(CyphalAsync& bus) {
    auto gain = co_await bus.read_register<float>(9, "motor.gain", 100ms);
    if (!gain) co_return;

    auto actual = co_await bus.write_register(9, "motor.gain", *gain + 0.1f, 100ms);
    if (actual) {
        // *actual is the value returned by the node.
    }
}
```

</details>
