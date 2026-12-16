#include "LinuxCAN.h"
#ifdef __linux__
#include <fcntl.h>
#include <linux/can.h>
#include <linux/can/raw.h>
#include <net/if.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cstring>
#include <iostream>

#include "FDCAN_generic.h"

// NOLINTBEGIN(cppcoreguidelines-pro-type-vararg,hicpp-vararg,cppcoreguidelines-pro-bounds-array-to-pointer-decay,hicpp-no-array-decay,cppcoreguidelines-pro-type-cstyle-cast,cppcoreguidelines-pro-bounds-constant-array-index)
LinuxCAN::LinuxCAN(
    const std::string& can_interface,
    size_t queue_len,
    const UtilityConfig& utilities
)
    : AbstractCANProvider(CANARD_MTU_CAN_FD, CANFD_MTU, queue_len, utilities),
      socketcan_handler(socket(PF_CAN, SOCK_RAW, CAN_RAW)) {
    if (socketcan_handler < 0) {
        perror("Could not open socket");
        exit(1);
    }
    int enable_canfd = 1;
    if (setsockopt(
            socketcan_handler,
            SOL_CAN_RAW,
            CAN_RAW_FD_FRAMES,
            &enable_canfd,
            sizeof(enable_canfd)
        )) {
        perror("error when enabling CAN FD support\n");
        exit(1);
    }

    // non-blocking CAN frame receiving => reading from this socket does not
    // block execution
    fcntl(socketcan_handler, F_SETFL, O_NONBLOCK);

    struct ifreq ifr {};
    strncpy(ifr.ifr_name, can_interface.c_str(), IFNAMSIZ);
    ioctl(socketcan_handler, SIOCGIFINDEX, &ifr);

    struct sockaddr_can addr {};
    memset(&addr, 0, sizeof(addr));
    addr.can_family = AF_CAN;
    addr.can_ifindex = ifr.ifr_ifindex;
    if (bind(socketcan_handler, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        perror("Bind");
        exit(1);
    }

    can_pollfd.fd = socketcan_handler;
    can_pollfd.events = POLLIN;
}

LinuxCAN::~LinuxCAN() {
    close(socketcan_handler);
}

void LinuxCAN::lock_canard() {
    canard_mutex.lock();
}

void LinuxCAN::unlock_canard() {
    canard_mutex.unlock();
}

uint32_t LinuxCAN::len_to_dlc(size_t len) {
    return CanardFDCANLengthToDLC[len];
}
// NOLINTEND(cppcoreguidelines-pro-type-vararg,hicpp-vararg,cppcoreguidelines-pro-bounds-array-to-pointer-decay,hicpp-no-array-decay,cppcoreguidelines-pro-type-cstyle-cast,cppcoreguidelines-pro-bounds-constant-array-index)

size_t LinuxCAN::dlc_to_len(uint32_t dlc) {
    return fdcan_dlc_to_len(dlc);
}

void LinuxCAN::can_loop(bool no_tx) {
    process_canard_rx();
    if (!no_tx) {
        process_canard_tx();
    }
}

void LinuxCAN::can_loop_for(int timeout_ms) {
    receive(true, timeout_ms);
    process_canard_tx();
}

void LinuxCAN::process_canard_rx(bool all) {
    receive(all, CAN_RX_WAIT_MS);
}

void LinuxCAN::receive(bool all, int timeout_ms) {
    CanardFrame frame;
    struct canfd_frame raw_frame {};

    int status = poll(&can_pollfd, 1, timeout_ms);
    if (status == -1) {
        utilities.error_handler();
    }

    if (status > 0 &&
        (static_cast<unsigned>(can_pollfd.revents) & static_cast<unsigned>(POLLIN)) != 0U) {
        while (read_frame(&frame, static_cast<void*>(&raw_frame))) {
            accept_rx_frame(frame);
            if (!all) {
                break;
            }
        }
    }
}

bool LinuxCAN::read_frame(CanardFrame* rxf, void* data) {
    auto rxframe = static_cast<struct canfd_frame*>(data);
    const auto nbytes = read(socketcan_handler, rxframe, WIRE_MTU);
    if (nbytes != static_cast<ssize_t>(WIRE_MTU)) {  // only complete CAN frames are accepted
        return false;
    }

    rxf->extended_can_id = rxframe->can_id & ~CAN_EFF_FLAG;
    rxf->payload_size = (size_t)rxframe->len;
    rxf->payload = static_cast<void*>(&rxframe->data);

    return true;
}

int LinuxCAN::write_frame(const CanardTxQueueItem* ti) {
    struct canfd_frame txframe {};
    auto frame_size = sizeof(struct canfd_frame);
    txframe.len = ti->frame.payload_size;
    txframe.can_id = ti->frame.extended_can_id | CAN_EFF_FLAG;

    std::memcpy(&txframe.data, ti->frame.payload, ti->frame.payload_size);

    if (write(socketcan_handler, &txframe, frame_size) != static_cast<ssize_t>(frame_size)) {
        return -1;  // If the driver is busy, break.
    }
    return static_cast<int>(frame_size);
}
#endif
