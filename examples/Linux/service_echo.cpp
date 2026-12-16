#include <cyphal/allocators/sys/sys_allocator.h>
#include <cyphal/async_api.hpp>
#include <cyphal/providers/LinuxCAN.h>
#include <voltbro/echo/echo_service_1_0.hpp>

#include <chrono>
#include <cstring>
#include <iostream>
#include <string>

using namespace std::chrono_literals;

int main(int argc, char** argv) {
    auto bus = CyphalAsync::create_heap<LinuxCAN, SystemAllocator>(
        42, argc > 1 ? argv[1] : "vcan1.3", 64, DEFAULT_CONFIG);
    bus->start_threads();

    voltbro_echo_echo_service_Request_1_0 request{};
    constexpr char text[] = "service hil";
    request.ping.value.count = sizeof(text) - 1;
    std::memcpy(request.ping.value.elements, text, request.ping.value.count);

    auto future = bus->call_service(2, 101, request, 5s);
    auto response = future.get();
    if (!response) {
        std::cerr << (future.status() == RequestStatus::Timeout ? "Echo timed out" : "Echo failed") << '\n';
        return 1;
    }
    const auto& pong = response->pong.value;
    std::string reply(reinterpret_cast<const char*>(pong.elements), pong.count);
    std::cout << "Echo returned " << reply << '\n';
    return reply == text ? 0 : 1;
}
