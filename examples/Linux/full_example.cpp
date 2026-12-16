#include <cyphal/allocators/sys/sys_allocator.h>
#include <cyphal/async_api.hpp>
#include <cyphal/providers/LinuxCAN.h>
#include <cyphal_common_types.hpp>
#include <voltbro/echo/echo_msg_1_0.hpp>
#include <voltbro/echo/echo_service_1_0.hpp>

#include <chrono>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>

using namespace std::chrono_literals;

int main(int argc, char** argv) {
    auto bus = CyphalAsync::create_heap<LinuxCAN, SystemAllocator>(
        42, argc > 1 ? argv[1] : "vcan1.3", 64, DEFAULT_CONFIG);

    bool received = false;
    std::string greeting;
    bus->subscribe(5001, [&](const UInt32&, CanardRxTransfer*) { received = true; });
    bus->subscribe(5100, [&](const voltbro_echo_echo_msg_1_0& msg, CanardRxTransfer*) {
        greeting.assign(reinterpret_cast<const char*>(msg.ping.value.elements), msg.ping.value.count);
    });

    CanardTransferID tid = 0;
    UInt32 sent{777};
    bus->send_msg(&sent, 5000, &tid);
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (!received || greeting.empty()) {
        if (std::chrono::steady_clock::now() >= deadline) {
            std::cerr << "Missing telemetry on 5001 or 5100\n";
            return 1;
        }
        bus->loop();
        std::this_thread::sleep_for(1ms);
    }
    if (greeting != "hello from ArduinoCyphal") return 1;

    voltbro_echo_echo_service_Request_1_0 request{};
    constexpr char text[] = "hil ping";
    request.ping.value.count = sizeof(text) - 1;
    std::memcpy(request.ping.value.elements, text, request.ping.value.count);

    auto echo = bus->call_service(2, 101, request, 5s);
    auto gain = bus->write_register(2, "control.gain", 2.0F, 5s);
    auto last = bus->read_register<uint32_t>(2, "natural32.last", 5s);
    while (!echo.ready() || !gain.ready() || !last.ready()) {
        bus->loop();
        std::this_thread::sleep_for(1ms);
    }

    auto reply = echo.get();
    if (!reply || reply->pong.value.count != sizeof(text) - 1 ||
        std::memcmp(reply->pong.value.elements, text, sizeof(text) - 1) != 0) {
        std::cerr << "Echo service failed\n";
        return 1;
    }
    if (gain.get() != 2.0F || last.get() != sent.value) {
        std::cerr << "Register check failed\n";
        return 1;
    }
    std::cout << "full_example ok\n";
}
