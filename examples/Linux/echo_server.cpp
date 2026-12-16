#include <cyphal/allocators/sys/sys_allocator.h>
#include <cyphal/cyphal.h>
#include <cyphal/providers/LinuxCAN.h>
#include <cyphal_common_types.hpp>
#include <voltbro/echo/echo_service_1_0.hpp>
#include <unistd.h>

using EchoRequest = voltbro_echo_echo_service_Request_1_0;
using EchoResponse = voltbro_echo_echo_service_Response_1_0;

int main(int argc, char** argv) {
    auto bus = CyphalInterface::create_heap<LinuxCAN, SystemAllocator>(
        2, argc > 1 ? argv[1] : "vcan0", 64, DEFAULT_CONFIG);

    CanardTransferID tid = 0;
    bus->subscribe(5000, [&](const UInt32& msg, CanardRxTransfer*) {
        bus->send_msg(&msg, 5001, &tid);
    });
    bus->subscribe(101, CanardTransferKindRequest, [&](const EchoRequest& request, CanardRxTransfer* transfer) {
        EchoResponse response{};
        response.pong = request.ping;
        bus->send_response(&response, transfer);
    });

    bus->start_threads();
    for (;;) pause();
}
