#include "cyphal.h"
#include <cassert>
#include <iterator>

#ifdef __linux__
#include <iostream>
#include <stdexcept>
#endif

void CyphalInterface::push(
    const CanardMicrosecond tx_deadline_usec,
    const CanardTransferMetadata* const metadata,
    const size_t payload_size,
    const void* const payload
) const {
    check_push(enqueue(*metadata, payload_size, payload, tx_deadline_usec), *metadata);
}

int32_t CyphalInterface::enqueue(
    const CanardTransferMetadata& metadata,
    size_t size,
    const void* payload,
    CanardMicrosecond deadline
) const {
    provider->lock_canard();
    const auto result =
        canardTxPush(&provider->queue, &provider->canard, deadline, &metadata, size, payload);
    provider->unlock_canard();
    return result;
}

void CyphalInterface::check_push(
    int32_t push_state,
    [[maybe_unused]] const CanardTransferMetadata& metadata
) const {
    if (push_state == -CANARD_ERROR_OUT_OF_MEMORY) {
#ifdef __linux__
        std::cerr << "[Error: OOM] Tried to send to port: " << metadata.port_id
                  << ", node: " << +metadata.remote_node_id << std::endl;
#else
        utilities.error_handler();
#endif
        return;
    }
    if (push_state < 0) {
        utilities.error_handler();
    }
}

// Bounds-checked lookup in libcanard's fixed-size C arrays.
template <typename T, size_t N>
static T& canard_at(T (&items)[N], size_t index) {
    assert(index < N);
    return *std::next(std::begin(items), index);
}

static CanardRxSubscription*
find_subscription(CanardInstance& canard, CanardPortID port_id, CanardTransferKind kind) {
    auto* node = canard_at(canard.rx_subscriptions, kind);
    while (node) {
        auto* sub = reinterpret_cast<CanardRxSubscription*>(node);
        if (sub->port_id == port_id) {
            return sub;
        }
        node = port_id > sub->port_id ? node->lr[1] : node->lr[0];
    }
    return nullptr;
}

bool CyphalInterface::has_subscription(CanardPortID port_id, CanardTransferKind kind) const {
    if (static_cast<size_t>(kind) >= CANARD_NUM_TRANSFER_KINDS) {
        return false;
    }
    provider->lock_canard();
    const bool found = find_subscription(provider->canard, port_id, kind) != nullptr;
    provider->unlock_canard();
    return found;
}

void CyphalInterface::forget_response(const CanardRxTransfer& transfer) {
    // When a late response arrives just as its ID wraps, libcanard would discard
    // the next reply as a duplicate. Reset only this server's session on this port.
    // This relies on libcanard internals and synchronous dispatch by a single RX loop.
    // canardRxAccept has detached the payload and no new frame can have arrived
    // in the session yet, so only the session allocation needs to be freed.
    const auto& meta = transfer.metadata;
    provider->lock_canard();
    auto& canard = provider->canard;
    if (auto* sub = find_subscription(canard, meta.port_id, CanardTransferKindResponse)) {
        auto& session = canard_at(sub->sessions, meta.remote_node_id);
        canard.memory_free(&canard, session);
        session = nullptr;
    }
    provider->unlock_canard();
}

void CyphalInterface::unsubscribe(CanardPortID port_id, CanardTransferKind kind) {
    if (canardRxUnsubscribe(&provider->canard, kind, port_id) != 1) {
        utilities.error_handler();
    }
}

void CyphalInterface::halt() {
    provider->clear_queue();
    provider->lock_canard();
    auto& canard = provider->canard;
    for (size_t kind = 0; kind < CANARD_NUM_TRANSFER_KINDS; ++kind) {
        int32_t previous_port = -1;
        for (;;) {
            // Find the next port afresh: re-subscribing can rebalance the tree.
            auto* node = canard_at(canard.rx_subscriptions, kind);
            CanardRxSubscription* next = nullptr;
            while (node != nullptr) {
                auto* subscription = reinterpret_cast<CanardRxSubscription*>(node);
                if (subscription->port_id > previous_port) {
                    next = subscription;
                    node = node->lr[0];
                } else {
                    node = node->lr[1];
                }
            }
            if (next == nullptr) {
                break;
            }
            previous_port = next->port_id;
            // canardRxSubscribe frees old sessions and preserves user_reference.
            if (canardRxSubscribe(
                    &canard,
                    static_cast<CanardTransferKind>(kind),
                    next->port_id,
                    next->extent,
                    next->transfer_id_timeout_usec,
                    next
                ) < 0) {
                utilities.error_handler();
                break;
            }
        }
    }
    provider->unlock_canard();
}

void CyphalInterface::loop() {
    provider->can_loop();
}

void CyphalInterface::attach_provider(
    AbstractCANProvider* new_provider,
    ProviderPtr::deleter_type provider_deleter
) {
    if (provider) {
#ifdef __linux__
        std::cerr << "Tried to attach provider twice" << std::endl;
#endif
        utilities.error_handler();
    }
    provider = ProviderPtr(new_provider, provider_deleter);
}

void CyphalInterface::detach_provider() {
    provider.reset();
}

void CyphalInterface::clear_callback_subscriptions() {
    callback_subscriptions.clear();
}

#ifdef __linux__
void CyphalInterface::start_threads(uint64_t tx_delay_micros) {
    if (rx_thread.joinable() || tx_thread.joinable()) {
        throw std::logic_error("Cyphal threads already started");
    }
    threads_terminate_flag.store(false);
    rx_thread = std::thread([this] {
        while (!threads_terminate_flag.load()) {
            provider->can_loop(true);
        }
    });
    try {
        tx_thread = std::thread([this, tx_delay_micros] {
            while (!threads_terminate_flag.load()) {
                provider->process_canard_tx();
                usleep(tx_delay_micros);
            }
        });
    } catch (...) {
        CyphalInterface::stop_all_threads();
        throw;
    }
}

void CyphalInterface::stop_all_threads() {
    threads_terminate_flag.store(true);
    // A worker can request shutdown. The owner joins it before teardown.
    const auto self = std::this_thread::get_id();
    if (self == rx_thread.get_id() || self == tx_thread.get_id()) {
        return;
    }
    if (rx_thread.joinable()) {
        rx_thread.join();
    }
    if (tx_thread.joinable()) {
        tx_thread.join();
    }
}
#endif

CyphalInterface::~CyphalInterface() {
#ifdef __linux__
    CyphalInterface::stop_all_threads();
#endif
    clear_callback_subscriptions();
    if (provider) {
        provider->clear_queue();
    }
}
