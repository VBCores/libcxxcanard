#pragma once

#include <unistd.h>
#include <array>
#include <atomic>
#include <memory>
#include <thread>
#include <type_traits>
#include <vector>

#include "cyphal/definitions.h"
#include "cyphal/interfaces.h"
#include "cyphal/types.hpp"
#include "providers/provider.h"

/// Default time to transmit a queued transfer, in microseconds.
constexpr uint64_t DEFAULT_TIMEOUT_MICROS = 1000000;

/// Listener for completed incoming transfers.
using TransferListener = IListener<CanardRxTransfer*>;

inline void delete_provider(AbstractCANProvider* provider) {
    std::default_delete<AbstractCANProvider>{}(provider);
}

template <class T>
void destroy_provider(AbstractCANProvider* provider) {
    static_cast<T*>(provider)->~T();
}

using ProviderPtr = std::unique_ptr<AbstractCANProvider, void (*)(AbstractCANProvider*)>;

/// A Cyphal/CAN node. Use create_heap() for shared ownership or create_bss() for caller-owned
/// storage. Configure subscriptions before starting background transport.
class CyphalInterface : public std::enable_shared_from_this<CyphalInterface> {
private:
    const CanardNodeID node_id;
    const UtilityConfig utilities;
    ProviderPtr provider;
    std::vector<std::unique_ptr<TransferListener>> callback_subscriptions;
#ifdef __linux__
    std::thread rx_thread;
    std::thread tx_thread;
    std::atomic<bool> threads_terminate_flag{false};
#endif

    int32_t enqueue(
        const CanardTransferMetadata& metadata,
        size_t size,
        const void* payload,
        CanardMicrosecond deadline
    ) const;
    void check_push(int32_t result, const CanardTransferMetadata& metadata) const;
    template <typename T>
    int32_t enqueue_transfer(
        const T* obj,
        const CanardTransferMetadata& metadata,
        uint64_t timeout_delta
    ) const;

protected:
    template <class Interface, typename Provider, class Allocator, class... Args>
    static Interface* create_bss_impl(
        std::byte* buffer,
        CanardNodeID node_id,
        typename Provider::Handler handler,
        size_t queue_len,
        const UtilityConfig& config,
        Args&&... args
    ) {
        std::byte** inout_buffer = &buffer;
        AbstractCANProvider* provider = Provider::template create_bss<Allocator>(
            inout_buffer,
            handler,
            node_id,
            queue_len,
            config,
            std::forward<Args>(args)...
        );

        std::byte* interface_ptr = *inout_buffer;
        // NOLINTBEGIN(cppcoreguidelines-owning-memory)
        auto interface =
            new (interface_ptr) Interface(node_id, config, provider, destroy_provider<Provider>);
        // NOLINTEND(cppcoreguidelines-owning-memory)

        return interface;
    }

    template <class Interface, typename Provider, class Allocator, class... Args>
    static std::shared_ptr<Interface> create_heap_impl(
        CanardNodeID node_id,
        typename Provider::Handler handler,
        size_t queue_len,
        Args&&... args,
        const UtilityConfig& config
    ) {
        auto interface = std::shared_ptr<Interface>(new Interface(node_id, config, nullptr));
        AbstractCANProvider* provider = Provider::template create_heap<Allocator>(
            handler,
            node_id,
            queue_len,
            std::forward<Args>(args)...,
            interface->get_utilities()
        );
        interface->attach_provider(provider);

        return interface;
    }

#ifdef __linux__
    void loop_for(int timeout_ms) { provider->can_loop_for(timeout_ms); }
#endif
    void attach_provider(
        AbstractCANProvider* provider,
        ProviderPtr::deleter_type provider_deleter = delete_provider
    );
    void forget_response(const CanardRxTransfer& transfer);
    void detach_provider();
    void clear_callback_subscriptions();

public:
    // For custom providers. Applications normally use create_bss() or create_heap().
    CyphalInterface(
        CanardNodeID node_id,
        UtilityConfig config,
        AbstractCANProvider* provider,
        ProviderPtr::deleter_type provider_deleter = delete_provider
    )
        : node_id(node_id), utilities(std::move(config)), provider(provider, provider_deleter) {}
    virtual ~CyphalInterface();

    /// Construct the node in aligned caller-owned storage. Keep it alive until destruction.
    /// @param buffer Space for the allocator, provider and interface, in that order.
    /// @param node_id Unique local node ID in the range 0 to 127.
    /// @param handler SocketCAN interface name or STM32 FDCAN handle.
    /// @param queue_len Transmit capacity in CAN frames.
    /// @param config Monotonic clock and error handler.
    /// @param args Additional allocator arguments, such as a memory arena.
    /// @return A pointer into the buffer. Do not call delete on it.
    template <typename Provider, class Allocator, class... Args>
    static CyphalInterface* create_bss(
        std::byte* buffer,
        CanardNodeID node_id,
        typename Provider::Handler handler,
        size_t queue_len,
        const UtilityConfig& config,
        Args&&... args
    ) {
        return create_bss_impl<CyphalInterface, Provider, Allocator, Args...>(
            buffer,
            node_id,
            handler,
            queue_len,
            config,
            std::forward<Args>(args)...
        );
    }
    /// Create a node with shared ownership.
    /// @param node_id Unique local node ID in the range 0 to 127.
    /// @param handler SocketCAN interface name or STM32 FDCAN handle.
    /// @param queue_len Maximum number of CAN frames queued for transmission.
    /// @param args Additional allocator arguments.
    /// @param config Clock and error callbacks. Linux applications can use DEFAULT_CONFIG.
    template <typename Provider, class Allocator, class... Args>
    static std::shared_ptr<CyphalInterface> create_heap(
        CanardNodeID node_id,
        typename Provider::Handler handler,
        size_t queue_len,
        Args&&... args,
        const UtilityConfig& config
    ) {
        return create_heap_impl<CyphalInterface, Provider, Allocator, Args...>(
            node_id,
            handler,
            queue_len,
            std::forward<Args>(args)...,
            config
        );
    }

    /// Return the clock and error callbacks for this node.
    const UtilityConfig& get_utilities() const { return utilities; }
    /// Return whether a provider is attached. This does not test remote connectivity.
    bool is_up() { return bool(provider); }
    /// Return the number of queued CAN frames, including frames of multi-frame transfers.
    size_t queue_size() {
        provider->lock_canard();
        size_t answer = provider->queue.size;
        provider->unlock_canard();
        return answer;
    }
    /// Discard unsent frames. Frames already passed to the controller cannot be recalled.
    void clear_queue() { provider->clear_queue(); }
    /** Release all TX/RX allocations and receive sessions, retaining subscriptions/listeners.
     * Stop transport and callbacks before calling. The allocator arena may then be reused;
     * subscription descriptors/listeners must reside outside that arena.
     */
    void halt();
    /** Restore allocator state after halt(), including after external arena reuse.
     * No transport access is permitted between halt() and reset(). Resume transport
     * only after reset() completes; subscriptions and node configuration are retained.
     */
    void reset() { provider->allocator->reset(); }
    /// Return true while the local transmit queue contains frames.
    bool has_unsent_frames() {
        if (!provider) {
            return false;
        }
        provider->lock_canard();
        bool answer = canardTxPeek(&provider->queue) != nullptr;
        provider->unlock_canard();
        return answer;
    }
    /// Service the transmit queue once, for example during shutdown. May send several frames.
    void process_tx_once() {  // needed for finalization of the whole program
        if (!provider) {
            return;
        }
        provider->process_canard_tx();
    }

    /// Receive frames and run completed transfer callbacks on this thread.
    /// @param all Pass false to consume at most one frame, which may be part of a larger transfer.
    void process_canard_rx(bool all = true) { provider->process_canard_rx(all); }
    /// Transmit queued frames until the provider is busy or the queue is empty.
    /// @param all Pass false to process at most one queue entry, including an expired frame.
    void process_canard_tx(bool all = true) { provider->process_canard_tx(all); }
    /// Check STM32 FDCAN controller status. Has no effect on Linux.
    void update_fdcan_status() { provider->update_fdcan_status(); }

    /// Run one receive and transmit pass, including subscription callbacks. Call repeatedly in
    /// manual mode. On Linux an idle receive can wait up to 50 ms.
    virtual void loop();
#ifdef __linux__
    /// Start Linux receive and transmit workers. Do not call loop() while they are active.
    /// @param tx_delay_micros Delay between transmit passes in microseconds.
    virtual void start_threads(uint64_t tx_delay_micros = CAN_TX_DELAY_US);
    /// Stop Linux workers. Call on the control thread before releasing resources used by callbacks.
    virtual void stop_all_threads();
#endif

    void push(
        CanardMicrosecond tx_deadline_usec,
        const CanardTransferMetadata* metadata,
        size_t payload_size,
        const void* payload
    ) const;
    /// Test whether this port already has a subscription of the given transfer kind.
    bool has_subscription(CanardPortID port_id, CanardTransferKind kind) const;
    void unsubscribe(CanardPortID port_id, CanardTransferKind kind);
    // TEMPLATES
    template <typename CyphalPayload>
    void
    subscribe(CanardPortID port_id, CanardTransferKind kind, CanardRxSubscription* subscription);
    /// Subscribe to a subject. The typed callback receives a payload reference and a transfer
    /// pointer. Copy data you need after the callback returns. Register only one callback per port
    /// and kind.
    template <typename Func>
    void subscribe(CanardPortID port_id, Func&& callback);
    /// Subscribe to a message, service request or response. The callback selects the payload type.
    template <typename Func>
    void subscribe(CanardPortID port_id, CanardTransferKind kind, Func&& callback);
    /// Subscribe to a subject with an explicit payload type, for example for a generic lambda.
    template <typename CyphalPayload, typename Func>
    void subscribe(CanardPortID port_id, Func&& callback);
    /// Subscribe with an explicit payload type and transfer kind. Include the generated .hpp for
    /// that type.
    template <typename CyphalPayload, typename Func>
    void subscribe(CanardPortID port_id, CanardTransferKind kind, Func&& callback);
    template <typename CyphalPayload>
    inline void send(
        CyphalPayload* obj,
        CanardPortID port,
        CanardTransferID* transfer_id,
        CanardPriority priority,
        CanardTransferKind transfer_kind,
        CanardNodeID to_node_id,
        uint64_t timeout_delta
    ) const;

    /// Serialize and queue a broadcast message. The payload may be reused after the call.
    /// @param obj Message to publish.
    /// @param port Subject ID.
    /// @param transfer_id Persistent counter for this subject. The call advances it automatically.
    /// @param timeout_delta Transmission deadline relative to now, in microseconds. Defaults to one
    /// second.
    /// @param priority CAN arbitration priority.
    template <typename ObjType>
    inline void send_msg(
        ObjType* obj,
        CanardPortID port,
        CanardTransferID* transfer_id,
        uint64_t timeout_delta = DEFAULT_TIMEOUT_MICROS,
        CanardPriority priority = CanardPriorityNominal
    ) const;
    /// Queue a reply from inside a service request callback.
    /// @param obj Response payload.
    /// @param transfer Incoming request metadata, used to address and correlate the reply.
    /// @param timeout_delta Relative transmission deadline in microseconds.
    template <typename ObjType>
    inline void send_response(
        ObjType* obj,
        CanardRxTransfer* transfer,
        uint64_t timeout_delta = DEFAULT_TIMEOUT_MICROS
    ) const;
    /// Queue a service request without waiting for a response. Subscribe to responses first.
    /// @param obj Request payload.
    /// @param port Service ID.
    /// @param transfer_id Counter for this service and destination. The call advances it
    /// automatically.
    /// @param to_node_id Destination node ID.
    /// @param timeout_delta Relative transmit deadline in microseconds. Set a separate response
    /// deadline.
    /// @param priority CAN arbitration priority.
    template <typename ObjType>
    inline void send_request(
        ObjType* obj,
        CanardPortID port,
        CanardTransferID* transfer_id,
        CanardNodeID to_node_id,
        uint64_t timeout_delta = DEFAULT_TIMEOUT_MICROS,
        CanardPriority priority = CanardPriorityNominal
    ) const;

    /// Queue a service request with a relative transmit deadline in microseconds.
    /// Return true and advance the five-bit ID only if all frames were queued. No response is
    /// awaited.
    template <typename T>
    bool try_send_request(
        const T* obj,
        CanardPortID port,
        CanardTransferID* transfer_id,
        CanardNodeID target,
        uint64_t timeout_delta = DEFAULT_TIMEOUT_MICROS,
        CanardPriority priority = CanardPriorityNominal
    ) const {
        const CanardTransferMetadata
            metadata{priority, CanardTransferKindRequest, port, target, *transfer_id};
        if (enqueue_transfer(obj, metadata, timeout_delta) <= 0) {
            return false;
        }
        *transfer_id = (*transfer_id + 1U) & CANARD_TRANSFER_ID_MAX;
        return true;
    }

    template <typename CyphalPayload>
    inline void deserialize_transfer(CyphalPayload* obj, CanardRxTransfer* transfer) const;
};

/// Create an embedded node with shared ownership. Forward the arguments to its constructor and call
/// begin() before use.
template <typename T, typename... Args>
std::shared_ptr<T> make_cyphal(Args&&... args) {
    static_assert(
        std::is_base_of_v<CyphalInterface, T>,
        "make_cyphal<T>() requires T to derive from CyphalInterface"
    );
    return std::shared_ptr<T>(new T(std::forward<Args>(args)...));
}

#include "cyphal.tpp"
