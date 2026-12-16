#include <cyphal/allocators/sys/sys_allocator.h>
#include <cyphal/cyphal.h>
#include <cyphal/providers/G4CAN.h>
#include <uavcan/primitive/scalar/Natural32_1_0.hpp>

// Call once after configuring and starting FDCAN. This function owns the main loop.
void run_echo(FDCAN_HandleTypeDef* fdcan, const UtilityConfig& config) {
    using Natural32 = uavcan_primitive_scalar_Natural32_1_0;
    auto bus = CyphalInterface::create_heap<G4CAN, SystemAllocator>(2, fdcan, 64, config);
    CanardTransferID tid = 0;
    bus->subscribe(5000, [&](const Natural32& msg, CanardRxTransfer*) {
        bus->send_msg(&msg, 5001, &tid);
    });
    for (;;) {
        bus->loop();
    }
}
