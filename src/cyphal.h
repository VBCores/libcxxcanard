
#pragma once

#undef Error_Handler
#undef Error_Handler()
                
#ifdef ARDUINO
extern "C" {
void __attribute__((weak, noreturn)) exit(int _) {
    while(true){};
}
}
#endif
#define STM32G4
#define HAL_FDCAN_MODULE_ENABLED

#include <functional>

#if defined(STM32G4)
#include "stm32g4xx_hal.h"
#include "stm32g4xx_hal_fdcan.h"
#elif defined(STM32G0)
#include "stm32g0xx.h"
#include "stm32g0xx_hal.h"
#include "stm32g0xx_hal_fdcan.h"
#endif
#if defined(STM32G4) || defined(STM32G0)
// TODO: rework this dependency
#if __has_include("voltbro/utils.hpp")
#include "voltbro/utils.hpp"
#else
#define CRITICAL_SECTION(code) code
#endif
#else
#define CRITICAL_SECTION(code) code
#include <unistd.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <utility>
#endif

// timestamp conversion macros
#define SEC_TO_US(sec) ((sec) * 1000000)
#define NS_TO_US(ns) ((ns) / 1000)

#ifdef __linux__
inline namespace cyphal_linux {
uint64_t _micros_64();
}
constexpr int CAN_RX_WAIT_MS = 50;
/// Default delay between Linux transmit passes, in microseconds.
constexpr uint64_t CAN_TX_DELAY_US = 50;
#endif

// NOLINTBEGIN(cppcoreguidelines-avoid-const-or-ref-data-members)
/// Clock and error callbacks copied into the node at creation.
struct UtilityConfig {
    /// Monotonic time source with microsecond resolution.
    using micros_64_type = std::function<uint64_t()>;
    /// Called when a transport operation reports an error.
    using error_handler_type = std::function<void()>;

    const micros_64_type micros_64;
    const error_handler_type error_handler;

    /// @param micros Monotonic clock returning elapsed microseconds as uint64_t.
    /// @param handler Application callback for transport errors. The Linux default exits the
    /// process.
    explicit UtilityConfig(micros_64_type&& micros, error_handler_type&& handler) noexcept
        : micros_64(std::forward<micros_64_type>(micros)),
          error_handler(std::forward<error_handler_type>(handler)) {}
};
// NOLINTEND(cppcoreguidelines-avoid-const-or-ref-data-members)

#ifdef __linux__
/// Linux clock and a fatal error handler that exits with status 1.
extern const UtilityConfig DEFAULT_CONFIG;
#endif

template <typename T>
class IListener {
public:
    virtual void accept(T) = 0;
    virtual ~IListener() = default;
};

#include <tuple>
#include <type_traits>

#include "libcanard/canard.h"

/**
 * Абстрактный менеджер памяти. Сам по себе ничего не делает, вместо него надо передавать экземпляр
 * наследника - `o1` или `sys`.
 */
class AbstractAllocator {
protected:
    const UtilityConfig& utilities;

public:
    explicit AbstractAllocator(const UtilityConfig& utilities) : utilities(utilities) {}

    AbstractAllocator(const AbstractAllocator&) = delete;
    AbstractAllocator& operator=(const AbstractAllocator&) = delete;
    AbstractAllocator(AbstractAllocator&&) = delete;
    AbstractAllocator& operator=(AbstractAllocator&&) = delete;

    virtual void* allocate(CanardInstance* ins, size_t amount) = 0;
    virtual void free(CanardInstance* ins, void* pointer) = 0;
    // Called only after all allocations have been released, while transport is stopped.
    virtual void reset() {}
    virtual ~AbstractAllocator() = default;
};

#include "o1heap/o1heap.h"


/// Use a fixed-size pool for CAN allocations. Select this allocator as the second factory template
/// argument.
class O1Allocator : public AbstractAllocator {
private:
    O1HeapInstance* o1heap = nullptr;
    void* memory_arena;
    size_t arena_size = 0;
    void align_self(size_t size);
    bool is_self_allocated = false;

public:
    /// Use a caller-owned memory arena of the given size in bytes. Keep it alive while the node is
    /// active.
    O1Allocator(size_t size, void* memory, const UtilityConfig& utilities);
    /// Allocate a private pool of the given size in bytes.
    explicit O1Allocator(size_t size, const UtilityConfig& utilities);
    ~O1Allocator() override;
    void reset() override;

    void* allocate(CanardInstance* ins, size_t amount) override;
    void free(CanardInstance* ins, void* pointer) override;

    [[nodiscard]] const O1HeapInstance* get_heap() const { return o1heap; }
};


/// Use the system heap for CAN allocations. Select this allocator as the second factory template
/// argument.
class SystemAllocator : public AbstractAllocator {
public:
    // NOTE: <size> parameter required by the interface, but not used in this implementation
    // TODO: do something with size value?
    explicit SystemAllocator(size_t size, const UtilityConfig& utilities)
        : AbstractAllocator(utilities) {}
    void* allocate(CanardInstance* ins, size_t amount) override;
    void free(CanardInstance* ins, void* pointer) override;
};

#include <array>
#include <cstdint>


extern const std::array<uint32_t, 65> CanardFDCANLengthToDLC;
extern size_t fdcan_dlc_to_len(uint32_t dlc);

#include <functional>
#include <memory>
#ifdef __linux__
#include <iostream>
#endif

#include "libcanard/canard.h"

inline void delete_allocator(AbstractAllocator* allocator) {
    std::default_delete<AbstractAllocator>{}(allocator);
}

template <class T>
void destroy_allocator(AbstractAllocator* allocator) {
    static_cast<T*>(allocator)->~T();
}

using AllocatorPtr = std::unique_ptr<AbstractAllocator, void (*)(AbstractAllocator*)>;

inline void* alloc_f(CanardInstance* ins, size_t amount) {
    auto* allocator = static_cast<AbstractAllocator*>(ins->user_reference);
    if (allocator == nullptr) {
#ifdef __linux__
        std::cerr << "Tried to allocate canard memory before creating provider&allocator!"
                  << std::endl;
#endif
        exit(1);
    }
    return allocator->allocate(ins, amount);
}
inline void free_f(CanardInstance* ins, void* pointer) {
    auto* allocator = static_cast<AbstractAllocator*>(ins->user_reference);
    if (allocator == nullptr) {
#ifdef __linux__
        std::cerr << "Tried to free (?) canard memory before creating provider&allocator!"
                  << std::endl;
#endif
        exit(1);
    }
    return allocator->free(ins, pointer);
}

// 1 for tx, 1 for rx, 0.5 for misc (subs, multipart msgs, etc.)
constexpr float QUEUE_SIZE_MULT = 2.5F;
constexpr size_t DEFAULT_QUEUE_SIZE = 200;

/**
 * Абстрактная обертка вокруг основного функционала CAN.
 */
class AbstractCANProvider {
    friend class CyphalInterface;

protected:
    const size_t CANARD_MTU;
    const size_t WIRE_MTU;
    CanardTxQueue queue;
    CanardInstance canard{};
    const UtilityConfig& utilities;
    AllocatorPtr allocator;

    // Feed one received frame into libcanard; transport polling is separate.
    void accept_rx_frame(const CanardFrame& frame);

    AbstractCANProvider(size_t canard_mtu, size_t wire_mtu, const UtilityConfig& utilities)
        : AbstractCANProvider(canard_mtu, wire_mtu, DEFAULT_QUEUE_SIZE, utilities) {}
    AbstractCANProvider(
        size_t canard_mtu,
        size_t wire_mtu,
        size_t queue_len,
        const UtilityConfig& utilities
    )
        : CANARD_MTU(canard_mtu),
          WIRE_MTU(wire_mtu),
          queue(canardTxInit(queue_len, CANARD_MTU)),
          utilities(utilities),
          allocator(nullptr, delete_allocator) {}

    template <class T>
    void setup(T* ptr, CanardNodeID node_id, AllocatorPtr::deleter_type allocator_deleter) {
        using namespace std::placeholders;

        if (allocator) {
#ifdef __linux__
            std::cerr << "Tried to call setup in provider twice!" << std::endl;
#endif
            utilities.error_handler();
        }
        allocator = AllocatorPtr(ptr, allocator_deleter);

        canard = canardInit(alloc_f, free_f);
        canard.user_reference = allocator.get();
        canard.node_id = node_id;
    }

    virtual void lock_canard() {};
    virtual void unlock_canard() {};

public:
    using Handler = void;

    AbstractCANProvider() = delete;
    AbstractCANProvider(const AbstractCANProvider&) = delete;
    AbstractCANProvider& operator=(const AbstractCANProvider&) = delete;
    AbstractCANProvider(AbstractCANProvider&&) = delete;
    AbstractCANProvider& operator=(AbstractCANProvider&&) = delete;

    virtual uint32_t len_to_dlc(size_t len) = 0;
    virtual size_t dlc_to_len(uint32_t dlc) = 0;
    virtual void can_loop(bool no_tx = false) = 0;
#ifdef __linux__
    // Providers with a blocking RX wait can honor a shorter application deadline.
    virtual void can_loop_for(int /*timeout_ms*/) { can_loop(); }
#endif
    virtual void process_canard_rx(bool all = true) = 0;
    virtual void update_fdcan_status() {}
    virtual bool read_frame(CanardFrame*, void* data) = 0;
    virtual int write_frame(const CanardTxQueueItem* ti) = 0;
    void process_canard_tx(bool all = true);
    void clear_queue();

    virtual ~AbstractCANProvider();
};

// Time to transmit one frame + delay for 25ns bit time ~ (25*29 (ext id) + 25*64 (body)) * 1.5
constexpr int ONE_FULL_FRAME_T = 2620;
// Cycles = ONE_FULL_FRAME_T / 200 * 32
constexpr int ONE_FULL_FRAME_CYCLES = 420;
// 32 cycles ~~ 200 ns delay for 160MHz core clock
constexpr int CYCLES_200NS_DELAY_DEFAULT = 32;

__attribute__((optimize("O1"))) static inline void delay_cycles(
    uint16_t cycles = CYCLES_200NS_DELAY_DEFAULT
) {
    /* Reference:
     https://developer.arm.com/documentation/ddi0439/b/Programmers-Model/Instruction-set-summary/Cortex-M4-instructions?lang=en
     *
     * // 6 тактов на (cycles - 8) / 5
       sub     r3, r0, #5         // 1 такт
       ldr     r2, .L6            // 2 такта
       smull   r1, r2, r3, r2     // 1 такт
       asr     r3, r3, #31        // 1 такт
       rsb     r3, r3, r2, asr #1 // 1 такт
     *
     * // 2 такта на стартовую проверку
       ands    r3, r3, #255       // 1 такт
       bxeq    lr                 // 1 такт ("Conditional branch completes in a single cycle if the
     branch is not taken.")
     *
     * // ~5 тактов на цикл
       .L3:
       nop                       // 1 такт
       sub     r3, r3, #1        // 1 такт
       ands    r3, r3, #255      // 1 такт
       bne     .L3               // 1 + 1-3 такта, в среднем 2(3?)
     *
     * Всего 5 тактов на цикл + 8 в начале.
     */
    constexpr uint8_t SETUP_CYCLES = 8;
    constexpr uint8_t LOOP_CYCLES = 5;

    uint8_t real_cycles = (cycles - SETUP_CYCLES) / LOOP_CYCLES;
    while (real_cycles--) {
        // NOLINTBEGIN(hicpp-no-assembler)
        __asm__("nop");
        // NOLINTEND(hicpp-no-assembler)
    }
}
#if (defined(STM32G) || defined(STM32G4) || defined(STM32G0)) && defined(HAL_FDCAN_MODULE_ENABLED)


#include <utility>

/// STM32 HAL provider. Pass an FDCAN handle and route incoming extended frames to RX FIFO 0.
class G4CAN : public AbstractCANProvider {
public:
    using Handler = FDCAN_HandleTypeDef*;

private:
    FDCAN_HandleTypeDef* handler;
    G4CAN(Handler handler, size_t queue_len, const UtilityConfig& utilities)
        : AbstractCANProvider(CANARD_MTU_CAN_FD, 72, queue_len, utilities), handler(handler) {}

public:
    template <class T, typename... Args>
    static G4CAN* create_bss(
        std::byte** inout_buffer,
        Handler handler,
        CanardNodeID node_id,
        size_t queue_len,
        const UtilityConfig& utilities,
        Args&&... args
    ) {
        std::byte* allocator_loc = *inout_buffer;
        // NOLINTBEGIN(cppcoreguidelines-owning-memory,cppcoreguidelines-pro-bounds-pointer-arithmetic,bugprone-narrowing-conversions,cppcoreguidelines-narrowing-conversions)
        auto allocator_ptr = new (allocator_loc)
            T(static_cast<size_t>(queue_len * sizeof(CanardTxQueueItem) * QUEUE_SIZE_MULT),
              std::forward<Args>(args)...,
              utilities);

        std::byte* provider_loc = allocator_loc + sizeof(T);
        auto ptr = new (provider_loc) G4CAN(handler, queue_len, utilities);
        // NOLINTEND(cppcoreguidelines-owning-memory,cppcoreguidelines-pro-bounds-pointer-arithmetic,bugprone-narrowing-conversions,cppcoreguidelines-narrowing-conversions)

        ptr->setup<T>(allocator_ptr, node_id, destroy_allocator<T>);

        *inout_buffer = provider_loc + sizeof(G4CAN);
        return ptr;
    }

    template <class T, typename... Args>
    static G4CAN* create_heap(
        Handler handler,
        CanardNodeID node_id,
        size_t queue_len,
        Args&&... args,
        const UtilityConfig& utilities
    ) {
        // NOLINTBEGIN(cppcoreguidelines-owning-memory,cppcoreguidelines-pro-bounds-pointer-arithmetic,bugprone-narrowing-conversions,cppcoreguidelines-narrowing-conversions)
        auto allocator_ptr = new T(
            static_cast<size_t>(queue_len * sizeof(CanardTxQueueItem) * QUEUE_SIZE_MULT),
            args...,
            utilities
        );
        auto ptr = new G4CAN(handler, queue_len, utilities);
        // NOLINTEND(cppcoreguidelines-owning-memory,cppcoreguidelines-pro-bounds-pointer-arithmetic,bugprone-narrowing-conversions,cppcoreguidelines-narrowing-conversions)
        ptr->setup<T>(allocator_ptr, node_id, delete_allocator);

        return ptr;
    }

    uint32_t len_to_dlc(size_t len) override;
    size_t dlc_to_len(uint32_t dlc) override;
    void can_loop(bool no_tx = false) override;
    void process_canard_rx(bool all = true) override;
    void update_fdcan_status() override;
    bool read_frame(CanardFrame* frame, void* data) override;
    int write_frame(const CanardTxQueueItem* ti) override;
};

HAL_StatusTypeDef
apply_filter(uint32_t filter_index, G4CAN::Handler hfdcan, const CanardFilter& filter);

#endif

#include <cstddef>
#include <cstdint>
#include <type_traits>

template <typename ObjType>
using cyphal_serializer = int8_t (*)(const ObjType* const, uint8_t* const, size_t* const);

template <typename ObjType>
using cyphal_deserializer = int8_t (*)(ObjType* const, const uint8_t*, size_t* const);

template <typename ObjType>
struct CyphalTypeTraits;

template <typename>
struct CyphalAlwaysFalse : std::false_type {};

template <typename T>
struct CyphalTypeTraits {
    static_assert(
        CyphalAlwaysFalse<T>::value,
        "Missing CyphalTypeTraits<T>. Include the generated C++ traits header for this DSDL type."
    );
};

// Specialized by the Nunavut service template for request types only.
template <typename Request>
struct CyphalServiceTraits;

#include <unistd.h>
#include <array>
#include <atomic>
#include <memory>
#include <thread>
#include <type_traits>
#include <vector>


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


#include <exception>
#include <functional>
#include <type_traits>
#include <utility>

#include "libcanard/canard.h"

class CyphalInterface;

template <typename T>
struct CyphalCallbackTraits : CyphalCallbackTraits<decltype(&T::operator())> {};

template <typename R, typename Payload>
struct CyphalCallbackTraits<R (*)(const Payload&, CanardRxTransfer*)> {
    using payload_type = Payload;
};

template <typename R, typename Payload>
struct CyphalCallbackTraits<R (*)(Payload&, CanardRxTransfer*)> {
    using payload_type = Payload;
};

template <typename R, typename Class, typename Payload>
struct CyphalCallbackTraits<R (Class::*)(const Payload&, CanardRxTransfer*) const> {
    using payload_type = Payload;
};

template <typename R, typename Class, typename Payload>
struct CyphalCallbackTraits<R (Class::*)(Payload&, CanardRxTransfer*) const> {
    using payload_type = Payload;
};

template <typename R, typename Class, typename Payload>
struct CyphalCallbackTraits<R (Class::*)(const Payload&, CanardRxTransfer*)> {
    using payload_type = Payload;
};

template <typename R, typename Class, typename Payload>
struct CyphalCallbackTraits<R (Class::*)(Payload&, CanardRxTransfer*)> {
    using payload_type = Payload;
};

template <typename Payload>
struct CyphalCallbackTraits<std::function<void(const Payload&, CanardRxTransfer*)>> {
    using payload_type = Payload;
};

template <typename CyphalPayload, typename Func>
class CyphalCallbackSubscription : public IListener<CanardRxTransfer*> {
private:
    CyphalInterface& interface;
    const CanardPortID port_id;
    const CanardTransferKind kind;
    CanardRxSubscription subscription = {};
    Func callback;

public:
    CyphalCallbackSubscription(
        CyphalInterface& interface,
        CanardPortID port_id,
        CanardTransferKind kind,
        Func&& callback
    )
        : interface(interface),
          port_id(port_id),
          kind(kind),
          callback(std::forward<Func>(callback)) {
        subscription.user_reference = static_cast<void*>(this);
        interface.template subscribe<CyphalPayload>(port_id, kind, &subscription);
    }

    void accept(CanardRxTransfer* transfer) override {
        CyphalPayload object{};
        interface.deserialize_transfer<CyphalPayload>(&object, transfer);
        callback(object, transfer);
    }

    ~CyphalCallbackSubscription() override {
#ifdef __cpp_exceptions
        try {
#endif
            interface.unsubscribe(port_id, kind);
#ifdef __cpp_exceptions
        } catch (...) {
            // A user error handler must not propagate an exception during teardown.
            std::terminate();
        }
#endif
    }
};


template <typename CyphalPayload>
inline void CyphalInterface::send(
    CyphalPayload* obj,
    CanardPortID port,
    CanardTransferID* transfer_id,
    CanardPriority priority,
    CanardTransferKind transfer_kind,
    CanardNodeID to_node_id,
    uint64_t timeout_delta
) const {
    const CanardTransferMetadata metadata{priority, transfer_kind, port, to_node_id, *transfer_id};
    check_push(enqueue_transfer(obj, metadata, timeout_delta), metadata);
    (*transfer_id)++;
}

template <typename CyphalPayload>
inline int32_t CyphalInterface::enqueue_transfer(
    const CyphalPayload* obj,
    const CanardTransferMetadata& metadata,
    uint64_t timeout_delta
) const {
    using TypeInfo = CyphalTypeTraits<CyphalPayload>;
    // Nunavut requires a non-null buffer even for empty requests such as GetInfo.
    constexpr size_t capacity = TypeInfo::buffer_size == 0 ? 1 : TypeInfo::buffer_size;
    std::array<uint8_t, capacity> buffer{};
    size_t cyphal_buf_size = TypeInfo::buffer_size;
    if (TypeInfo::serializer(obj, buffer.data(), &cyphal_buf_size) < 0) {
        return -CANARD_ERROR_INVALID_ARGUMENT;
    }

    return enqueue(metadata, cyphal_buf_size, buffer.data(), utilities.micros_64() + timeout_delta);
}

template <typename ObjType>
inline void CyphalInterface::send_msg(
    ObjType* obj,
    CanardPortID port,
    CanardTransferID* transfer_id,
    uint64_t timeout_delta,
    CanardPriority priority
) const {
    send<ObjType>(
        obj,
        port,
        transfer_id,
        priority,
        CanardTransferKindMessage,
        CANARD_NODE_ID_UNSET,
        timeout_delta
    );
}

template <typename ObjType>
inline void CyphalInterface::send_response(
    ObjType* obj,
    CanardRxTransfer* transfer,
    uint64_t timeout_delta
) const {
    const CanardTransferMetadata cyphal_transfer_metadata = {
        transfer->metadata.priority,
        CanardTransferKindResponse,
        transfer->metadata.port_id,
        transfer->metadata.remote_node_id,
        transfer->metadata.transfer_id
    };
    check_push(
        enqueue_transfer(obj, cyphal_transfer_metadata, timeout_delta),
        cyphal_transfer_metadata
    );
}

template <typename ObjType>
inline void CyphalInterface::send_request(
    ObjType* obj,
    CanardPortID port,
    CanardTransferID* transfer_id,
    CanardNodeID to_node_id,
    uint64_t timeout_delta,
    CanardPriority priority
) const {
    send<ObjType>(
        obj,
        port,
        transfer_id,
        priority,
        CanardTransferKindRequest,
        to_node_id,
        timeout_delta
    );
}

template <typename CyphalPayload>
inline void CyphalInterface::deserialize_transfer(CyphalPayload* obj, CanardRxTransfer* transfer)
    const {
    using TypeInfo = CyphalTypeTraits<CyphalPayload>;
    size_t inout_buf_size = TypeInfo::extent;
    if (TypeInfo::deserializer(obj, static_cast<uint8_t*>(transfer->payload), &inout_buf_size) <
        0) {
        utilities.error_handler();
    }
}

template <typename CyphalPayload>
inline void CyphalInterface::subscribe(
    CanardPortID port_id,
    CanardTransferKind kind,
    CanardRxSubscription* subscription
) {
    using TypeInfo = CyphalTypeTraits<CyphalPayload>;
    provider->lock_canard();
    const auto result = canardRxSubscribe(
        &provider->canard,
        kind,
        port_id,
        TypeInfo::extent,
        CANARD_DEFAULT_TRANSFER_ID_TIMEOUT_USEC,
        subscription
    );
    provider->unlock_canard();
    if (result != 1) {
        utilities.error_handler();
    }
}

template <typename Func>
inline void CyphalInterface::subscribe(CanardPortID port_id, Func&& callback) {
    using Payload = typename CyphalCallbackTraits<std::decay_t<Func>>::payload_type;
    subscribe<Payload>(port_id, CanardTransferKindMessage, std::forward<Func>(callback));
}

template <typename Func>
inline void
CyphalInterface::subscribe(CanardPortID port_id, CanardTransferKind kind, Func&& callback) {
    using Payload = typename CyphalCallbackTraits<std::decay_t<Func>>::payload_type;
    subscribe<Payload>(port_id, kind, std::forward<Func>(callback));
}

template <typename CyphalPayload, typename Func>
inline void CyphalInterface::subscribe(CanardPortID port_id, Func&& callback) {
    subscribe<CyphalPayload>(port_id, CanardTransferKindMessage, std::forward<Func>(callback));
}

template <typename CyphalPayload, typename Func>
inline void
CyphalInterface::subscribe(CanardPortID port_id, CanardTransferKind kind, Func&& callback) {
    using Subscription = CyphalCallbackSubscription<CyphalPayload, std::decay_t<Func>>;
    callback_subscriptions.emplace_back(
        new Subscription(*this, port_id, kind, std::forward<Func>(callback))
    );
}

#include <functional>
#include <memory>

#include "libcanard/canard.h"

/// Shared ownership of the node for the lifetime of a subscription.
using InterfacePtr = const std::shared_ptr<CyphalInterface>;
class IHasFilter {
public:
    virtual CanardFilter make_filter(CanardNodeID node_id) = 0;
    virtual ~IHasFilter() = default;
};

/// Receive a typed payload by overriding handler(const T&, CanardRxTransfer*).
/// Keep the subscription alive while listening. Stop receive processing before destroying it.
template <typename T>
class AbstractSubscription : public TransferListener, public IHasFilter {
    using Type = T;

protected:
    const CanardPortID port_id;
    const CanardTransferKind kind;
    InterfacePtr interface;
    CanardRxSubscription sub = {};

    virtual void handler(const Type&, CanardRxTransfer*) = 0;

public:
    // NOLINTBEGIN(modernize-pass-by-value)
    /// Listen for messages on the given subject.
    AbstractSubscription(InterfacePtr& interface, CanardPortID port_id)
        : AbstractSubscription(interface, port_id, CanardTransferKindMessage) {}
    /// Listen for the specified transfer kind. Each port and kind accepts one subscription.
    AbstractSubscription(InterfacePtr& interface, CanardPortID port_id, CanardTransferKind kind)
        : port_id(port_id), kind(kind), interface(interface) {
        sub.user_reference = static_cast<void*>(this);
        interface->subscribe<T>(port_id, kind, &sub);
    };
    // NOLINTEND(modernize-pass-by-value)

    /// Build a hardware acceptance filter for this subscription and local node ID.
    CanardFilter make_filter(CanardNodeID node_id) override {
        CanardFilter out = {};

        switch (kind) {
            case CanardTransferKindMessage:
                out = canardMakeFilterForSubject(sub.port_id);
                break;
            case CanardTransferKindRequest:
            case CanardTransferKindResponse:
                out = canardMakeFilterForService(sub.port_id, node_id);
                break;
        }

        return out;
    }

    void accept(CanardRxTransfer* transfer) override {
        // NOTE: I would like to NOT initialize this object to save cpu cycles
        //       but whatever else I do triggers a compiler warning -Wmaybe-uninitialized.
        //       Its somehow related to flto step? Since it appears at linking step after flto logs,
        //       even with "GNU push ignore warning" pragmas. Weird stuff.
        Type object{};
        interface->deserialize_transfer<T>(&object, transfer);
        handler(object, transfer);
    }

    ~AbstractSubscription() override { interface->unsubscribe(port_id, kind); };
};

#include <string>
#include <utility>


#include <uavcan/node/GetInfo_1_0.hpp>

using NodeInfoRequest = uavcan_node_GetInfo_Request_1_0;
using NodeInfoResponse = uavcan_node_GetInfo_Response_1_0;

class NodeInfoReader : public AbstractSubscription<NodeInfoRequest> {
private:
    NodeInfoResponse node_info;

public:
    NodeInfoReader(
        InterfacePtr interface,
        std::string&& name,
        uavcan_node_Version_1_0&& protocol_version,
        uavcan_node_Version_1_0&& hardware_version,
        uavcan_node_Version_1_0&& software_version,
        uint64_t software_vcs_revision_id
    );
    void handler(const NodeInfoRequest& request, CanardRxTransfer* transfer) override;
};

#include <array>
#include <functional>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>


#include <uavcan/_register/Name_1_0.h>
#include <uavcan/_register/Access_1_0.hpp>
#include <uavcan/_register/List_1_0.hpp>

/// Request payload for uavcan.register.Access.1.0.
using RegisterAccessRequest = uavcan_register_Access_Request_1_0;
/// Response payload for uavcan.register.Access.1.0.
using RegisterAccessResponse = uavcan_register_Access_Response_1_0;
/// Request payload for uavcan.register.List.1.0.
using RegisterListRequest = uavcan_register_List_Request_1_0;
/// Response payload for uavcan.register.List.1.0.
using RegisterListResponse = uavcan_register_List_Response_1_0;

/// Read or write one register. Return the resulting value and set the writable and persistence
/// flags.
using RegisterCallback = std::function<
    void(const uavcan_register_Value_1_0&, uavcan_register_Value_1_0&, RegisterAccessResponse&)>;
/// Register name paired with a callback. The callback receives the proposed value, output value and
/// response flags.
using RegisterDefinition = std::pair<std::string, RegisterCallback>;

/// Non-owning register table. The name array and callback must outlive the handler.
template <size_t N>
struct StaticRegisters {
    /// Names in register-list order. Each name must fit in 255 bytes.
    const std::array<std::string_view, N>& names;
    /// Handle a register by index. Always fill the current value and set the permission flags.
    void (*callback)(size_t, const uavcan_register_Value_1_0&, uavcan_register_Value_1_0&, RegisterAccessResponse&);
};

/// Serve the standard List and Access services for N registers. Use unique names of 1 to 255 bytes.
/// An empty input requests a read. Return the actual value for both reads and writes.
template <size_t N, typename Storage = std::array<RegisterDefinition, N>>
class RegistersHandler : public AbstractSubscription<RegisterListRequest>,
                         public AbstractSubscription<RegisterAccessRequest> {
private:
    Storage registers;
    [[nodiscard]] std::string_view name_at(size_t index) const {
        if constexpr (std::is_same_v<Storage, StaticRegisters<N>>) {
            return registers.names[index];
        } else {
            return registers[index].first;
        }
    }

public:
    /// Move the register table into the handler and start listening on the given interface.
    RegistersHandler(Storage&& registers_list, InterfacePtr interface)
        : AbstractSubscription<RegisterListRequest>(
              interface,
              uavcan_register_List_1_0_FIXED_PORT_ID_,
              CanardTransferKindRequest
          ),
          AbstractSubscription<RegisterAccessRequest>(
              interface,
              uavcan_register_Access_1_0_FIXED_PORT_ID_,
              CanardTransferKindRequest
          ),
          registers(std::move(registers_list)) {}

    /// Combine acceptance filters for List and Access requests to the local node.
    CanardFilter make_filter(CanardNodeID node_id) override {
        CanardFilter access_filter =
            AbstractSubscription<RegisterAccessRequest>::make_filter(node_id);
        CanardFilter list_filter = AbstractSubscription<RegisterListRequest>::make_filter(node_id);
        return canardConsolidateFilters(&access_filter, &list_filter);
    }

    void handler(const RegisterListRequest& register_list_request, CanardRxTransfer* transfer)
        override {
        RegisterListResponse register_list_response = {};

        uavcan_register_Name_1_0 name = {};

        if (register_list_request.index < N) {
            const auto register_name = name_at(register_list_request.index);
            memcpy(name.name.elements, register_name.data(), register_name.size());
            name.name.count = register_name.size();
        }
        register_list_response.name = name;

        AbstractSubscription<RegisterListRequest>::interface->send_response(
            &register_list_response,
            transfer
        );
    };

    void handler(const RegisterAccessRequest& register_access_request, CanardRxTransfer* transfer)
        override {
        RegisterAccessResponse register_access_response = {};

        InterfacePtr interface = AbstractSubscription<RegisterAccessRequest>::interface;

        register_access_response.timestamp.microsecond = interface->get_utilities().micros_64();
        uavcan_register_Value_1_0 value = {};

        for (size_t index = 0; index < N; ++index) {
            const auto register_name = name_at(index);
            if (register_name.size() != register_access_request.name.name.count) {
                continue;
            }
            if (memcmp(
                    register_name.data(),
                    register_access_request.name.name.elements,
                    register_access_request.name.name.count
                ) != 0) {
                continue;
            }
            if constexpr (std::is_same_v<Storage, StaticRegisters<N>>) {
                registers.callback(
                    index,
                    register_access_request.value,
                    value,
                    register_access_response
                );
            } else {
                registers[index]
                    .second(register_access_request.value, value, register_access_response);
            }
            break;
        }
        register_access_response.value = value;
        AbstractSubscription<RegisterAccessRequest>::interface->send_response(
            &register_access_response,
            transfer
        );
    };
};

#include <cstring>
#include <iterator>
#include <new>

static constexpr uint8_t REGISTER_EMPTY_TAG = 0U;
static constexpr uint8_t REGISTER_INTEGER32_TAG = 5U;
static constexpr uint8_t REGISTER_STRING_TAG = 1U;
static constexpr uint8_t REGISTER_BIT_TAG = 3U;
static constexpr uint8_t REGISTER_REAL32_TAG = 13U;
static constexpr uint8_t REGISTER_NATURAL32_TAG = 9U;

// Pair each DSDL union member with its discriminant. Check the tag before reading.
namespace cyphal_register {
using Value = uavcan_register_Value_1_0;

template <class T>
constexpr auto field() {
    if constexpr (std::is_same_v<T, bool>) {
        return std::pair{REGISTER_BIT_TAG, &Value::bit};
    } else if constexpr (std::is_same_v<T, float>) {
        return std::pair{REGISTER_REAL32_TAG, &Value::real32};
    } else if constexpr (std::is_same_v<T, int32_t>) {
        return std::pair{REGISTER_INTEGER32_TAG, &Value::integer32};
    } else if constexpr (std::is_same_v<T, uint32_t>) {
        return std::pair{REGISTER_NATURAL32_TAG, &Value::natural32};
    } else {
        static_assert(
            std::is_same_v<T, std::string> || std::is_same_v<T, std::string_view>,
            "Unsupported register type"
        );
        return std::pair{REGISTER_STRING_TAG, &Value::_string};
    }
}

// Public parse helpers accept the first element. Typed async reads require a scalar.
template <class T>
bool read(const Value& input, T& result, bool scalar_only = false) {
    const auto [tag, member_ptr] = field<T>();
    if (input._tag_ != tag) {
        return false;
    }
    const auto& data = (input.*member_ptr).value;
    if constexpr (std::is_same_v<T, std::string>) {
        result.assign(reinterpret_cast<const char*>(std::data(data.elements)), data.count);
    } else {
        if (data.count == 0 || (scalar_only && data.count != 1)) {
            return false;
        }
        if constexpr (std::is_same_v<T, bool>) {
            result = (data.bitpacked[0] & 1U) != 0;
        } else {
            result = data.elements[0];
        }
    }
    return true;
}

template <class T>
void write(Value& out, const T& value) {
    const auto [tag, member_ptr] = field<T>();
    out._tag_ = tag;
    // Start the selected member's lifetime in the existing union storage.
    auto& member = out.*member_ptr;
    using Payload = std::remove_reference_t<decltype(member)>;
    auto& data = (::new (&member) Payload)->value;
    if constexpr (std::is_convertible_v<const T&, std::string_view>) {
        data.count = value.size();
        if (!value.empty()) {
            std::memcpy(std::data(data.elements), value.data(), data.count);
        }
    } else {
        data.count = 1;
        if constexpr (std::is_same_v<T, bool>) {
            data.bitpacked[0] = value;
        } else {
            data.elements[0] = value;
        }
    }
}
}  // namespace cyphal_register

/// Read the first Bit element. Return false and leave the output unchanged for a different type or
/// empty array.
inline bool parse_register_bit(const uavcan_register_Value_1_0& value, bool& parsed) {
    return cyphal_register::read(value, parsed);
}

/// Read the first Real32 element. Return false and leave the output unchanged for a different type
/// or empty array.
inline bool parse_register_real32(const uavcan_register_Value_1_0& value, float& parsed) {
    return cyphal_register::read(value, parsed);
}

/// Read the first Integer32 element. Return false and leave the output unchanged for a different
/// type or empty array.
inline bool parse_register_integer32(const uavcan_register_Value_1_0& value, int32_t& parsed) {
    return cyphal_register::read(value, parsed);
}

/// Read the first Natural32 element. Return false and leave the output unchanged for a different
/// type or empty array.
inline bool parse_register_natural32(const uavcan_register_Value_1_0& value, uint32_t& parsed) {
    return cyphal_register::read(value, parsed);
}

/// Set the returned register value to a single Bit element.
inline void fill_register_bit(uavcan_register_Value_1_0& out, bool value) {
    cyphal_register::write(out, value);
}

/// Set the returned register value to a single Real32 element.
inline void fill_register_real32(uavcan_register_Value_1_0& out, float value) {
    cyphal_register::write(out, value);
}

/// Set the returned register value to a single Integer32 element.
inline void fill_register_integer32(uavcan_register_Value_1_0& out, int32_t value) {
    cyphal_register::write(out, value);
}

/// Set the returned register value to a single Natural32 element.
inline void fill_register_natural32(uavcan_register_Value_1_0& out, uint32_t value) {
    cyphal_register::write(out, value);
}

/// Copy a byte string to the output register. The caller must limit the value to 256 bytes.
inline void fill_register_string(uavcan_register_Value_1_0& out, std::string_view value) {
    cyphal_register::write(out, value);
}

#include <functional>
#include <map>
#include <optional>
#include <tuple>


/// Callback-based register client for one remote node. Override both typed handlers before using
/// it. Do not share the Access response port with another client on this interface.
class RegistersProxy : public AbstractSubscription<RegisterAccessResponse> {
private:
    std::map<CanardTransferID, std::tuple<std::string, uint64_t>> transfer_map;
    const CanardNodeID target_node_id;
    CanardTransferID register_access_transfer_id = 0;

    template <typename T>
    void request_generic(
        const std::string& name,
        std::optional<T> value,
        void (*filler)(uavcan_register_Value_1_0&, T)
    ) {
        RegisterAccessRequest request{0};
        size_t name_size = std::min(name.size(), sizeof(request.name.name.elements));
        std::memcpy(std::data(request.name.name.elements), name.c_str(), name_size);
        request.name.name.count = name_size;
        if (value) {
            filler(request.value, *value);
        } else {
            request.value._tag_ = REGISTER_EMPTY_TAG;
        }

        clean_transfer_map();
        transfer_map[register_access_transfer_id] =
            std::make_tuple(name, interface->get_utilities().micros_64() + DEFAULT_TIMEOUT_MICROS);
        interface->send_request(
            &request,
            uavcan_register_Access_1_0_FIXED_PORT_ID_,
            &register_access_transfer_id,
            target_node_id
        );
    }

#if __cplusplus >= 202002L
    // C++20: std::erase_if available natively
    void clean_transfer_map() {
        std::erase_if(transfer_map, [this](const auto& item) {
            const auto& [key, val] = item;
            return interface->get_utilities().micros_64() > std::get<uint64_t>(val);
        });
    }
#else
    // C++17 fallback: manual iterator-based erase
    void clean_transfer_map() {
        const uint64_t now = interface->get_utilities().micros_64();
        for (auto it = transfer_map.begin(); it != transfer_map.end(); /* no increment */) {
            if (now > std::get<uint64_t>(it->second)) {
                it = transfer_map.erase(it);  // erase returns the next valid iterator
            } else {
                ++it;
            }
        }
    }
#endif

public:
    /// Subscribe to Access responses for the target node.
    RegistersProxy(InterfacePtr& interface, CanardNodeID target_node_id)
        : AbstractSubscription<RegisterAccessResponse>(
              interface,
              uavcan_register_Access_1_0_FIXED_PORT_ID_,
              CanardTransferKindResponse
          ),
          target_node_id(target_node_id) {}

    /// Count tracked requests. Expired entries are cleaned when a new request is sent.
    size_t pending_requests() { return transfer_map.size(); }

    /// Request a Real32 register. Supply a value for a write or omit it for a read.
    void request_real32_value(const std::string& name, std::optional<float> value = std::nullopt) {
        request_generic<float>(name, value, &fill_register_real32);
    }

    /// Request a Natural32 register. Supply a value for a write or omit it for a read.
    void
    request_natural32_value(const std::string& name, std::optional<uint32_t> value = std::nullopt) {
        request_generic<uint32_t>(name, value, &fill_register_natural32);
    }

    void handler(const RegisterAccessResponse& register_response, CanardRxTransfer* transfer)
        override {
        if (transfer->metadata.remote_node_id != target_node_id) {
            return;
        }
        CanardTransferID key = transfer->metadata.transfer_id;
        if (transfer_map.count(key) == 0) {
            return;
        }
        const std::string& reg_name = std::get<std::string>(transfer_map[key]);
        float real = 0;
        uint32_t natural = 0;
        if (parse_register_real32(register_response.value, real)) {
            handle_float32(reg_name, real, transfer);
        } else if (parse_register_natural32(register_response.value, natural)) {
            handle_natural32(reg_name, natural, transfer);
        }
        transfer_map.erase(key);
    };

    /// Handle a Real32 reply. Copy the name and transfer metadata if needed after returning.
    virtual void
    handle_float32(const std::string& name, float value, CanardRxTransfer* transfer) = 0;
    /// Handle a Natural32 reply. Copy the name and transfer metadata if needed after returning.
    virtual void
    handle_natural32(const std::string& name, uint32_t value, CanardRxTransfer* transfer) = 0;
};

#if defined(STM32G0)
#include "stm32g0xx_hal.h"
#elif defined(STM32G4)
#include "stm32g4xx_hal.h"
#endif
#if defined(HAL_FDCAN_MODULE_ENABLED)

#include <functional>
#include <memory>


#include <uavcan/node/Health_1_0.h>
#include <uavcan/node/Mode_1_0.h>
#include <uavcan/diagnostic/Record_1_1.hpp>
#include <uavcan/node/Heartbeat_1_0.hpp>

// NOTE: MUST be implemented by user
#ifndef ARDUINO
#define millis_t millis
#define micros_t micros
millis_t millis_32();
micros_t micros_64();
#else
#include <Arduino.h>
#include "utils.h"
#define millis_t uint32_t
#define micros_t uint64_t
#define millis_32 millis
#define micros_64 micros
#endif

/// STM32 node with heartbeat, node information and register services.
/// Template arguments specify transmit capacity in frames, restart delay in milliseconds and
/// register count.
template <size_t QUEUE_SIZE, millis_t DELAY_ON_ERROR, size_t REGISTERS_COUNT>
class EmbeddedCyphal : public CyphalInterface {
protected:
    FDCAN_HandleTypeDef* hfdcan;
    std::byte cyphal_bss_buffer[sizeof(G4CAN) + sizeof(O1Allocator)] __attribute__((aligned(4)));
    bool _is_cyphal_on = false;
    uint8_t _health_status = uavcan_node_Health_1_0_NOMINAL;
    uint8_t _mode = uavcan_node_Mode_1_0_INITIALIZATION;
    millis_t _delay_cyphal_until_millis = 0;

    std::string node_name;
    uavcan_node_Version_1_0 protocol_version;
    uavcan_node_Version_1_0 hardware_version;
    uavcan_node_Version_1_0 software_version;
    uint64_t software_vcs_revision_id;
    std::array<RegisterDefinition, REGISTERS_COUNT> registers_list;
    std::unique_ptr<NodeInfoReader> node_info_reader;
    std::unique_ptr<RegistersHandler<REGISTERS_COUNT>> registers_handler;
    // Must match the arena size requested by G4CAN::create_bss().
    static const size_t CYPHAL_BUFFER_SIZE =
        static_cast<size_t>(QUEUE_SIZE * sizeof(CanardTxQueueItem) * QUEUE_SIZE_MULT);
    static inline std::byte cyphal_queue_buffer[CYPHAL_BUFFER_SIZE]
        __attribute__((aligned(O1HEAP_ALIGNMENT)));

    void heartbeat() {
        static CanardTransferID hbeat_transfer_id = 0;
        uavcan_node_Heartbeat_1_0 heartbeat_msg = {
            .uptime = (uint32_t)std::floor(millis_32() / 1000.0f),
            .health = {_health_status},
            .mode = {_mode},
            .vendor_specific_status_code = static_cast<uint8_t>(queue_size())
        };

        if (_is_cyphal_on) {
            send_msg(
                &heartbeat_msg,
                uavcan_node_Heartbeat_1_0_FIXED_PORT_ID_,
                &hbeat_transfer_id,
                MICROS_S * 2
            );
        }
    }

    void cyphal_error_handler() {
        _is_cyphal_on = false;
        clear_queue();
        // delay for half a second
        _delay_cyphal_until_millis = millis_32() + DELAY_ON_ERROR;
    }

    void restart_cyphal() {
        clear_queue();

        static CanardTransferID record_transfer_id = 0;
        uavcan_diagnostic_Record_1_1 record;
        record.severity.value = uavcan_diagnostic_Severity_1_0_ERROR;
        sprintf(
            reinterpret_cast<char*>(record.text.elements),
            "cyphal_error_handler was called internally"
        );
        record.text.count = strlen((char*)record.text.elements);

        send_msg(&record, uavcan_diagnostic_Record_1_1_FIXED_PORT_ID_, &record_transfer_id);

        _delay_cyphal_until_millis = 0;
        _is_cyphal_on = true;
    }

    void start_cyphal() {
        HAL_IMPORTANT(HAL_FDCAN_ConfigTxDelayCompensation(
            this->hfdcan,
            this->hfdcan->Init.DataTimeSeg1 * this->hfdcan->Init.DataPrescaler,
            0
        ))
        HAL_IMPORTANT(HAL_FDCAN_EnableTxDelayCompensation(this->hfdcan))
        HAL_IMPORTANT(HAL_FDCAN_Start(this->hfdcan))

        _is_cyphal_on = true;
    }

    void setup_builtin_subscriptions() {
        InterfacePtr interface = shared_from_this();
        node_info_reader = std::unique_ptr<NodeInfoReader>(new NodeInfoReader(
            interface,
            std::move(node_name),
            std::move(protocol_version),
            std::move(hardware_version),
            std::move(software_version),
            software_vcs_revision_id
        ));
        registers_handler = std::unique_ptr<RegistersHandler<REGISTERS_COUNT>>(
            new RegistersHandler<REGISTERS_COUNT>(std::move(registers_list), interface)
        );
    }

    void finish_cyphal_setup() {
        setup_builtin_subscriptions();
        setup_subscriptions();
        start_cyphal();
    }

public:
    /// Construct from an FDCAN handle, local ID, node name and register table. The longer overload
    /// accepts version metadata.
    explicit EmbeddedCyphal(
        FDCAN_HandleTypeDef* hfdcan,
        CanardNodeID node_id,
        std::string&& name,
        std::array<RegisterDefinition, REGISTERS_COUNT>&& registers_list
    )
        : EmbeddedCyphal(
              hfdcan,
              node_id,
              std::move(name),
              uavcan_node_Version_1_0{1, 0},
              uavcan_node_Version_1_0{1, 0},
              uavcan_node_Version_1_0{1, 0},
              0,
              std::move(registers_list)
          ) {}

    /// Provide protocol, hardware and software versions and a software revision for GetInfo
    /// replies.
    explicit EmbeddedCyphal(
        FDCAN_HandleTypeDef* hfdcan,
        CanardNodeID node_id,
        std::string&& name,
        uavcan_node_Version_1_0&& protocol_version,
        uavcan_node_Version_1_0&& hardware_version,
        uavcan_node_Version_1_0&& software_version,
        uint64_t software_vcs_revision_id,
        std::array<RegisterDefinition, REGISTERS_COUNT>&& registers_list
    )
        : CyphalInterface(
              node_id,
              UtilityConfig(micros_64, std::bind(&EmbeddedCyphal::cyphal_error_handler, this)),
              nullptr
          ),
          hfdcan(hfdcan),
          node_name(std::move(name)),
          protocol_version(std::move(protocol_version)),
          hardware_version(std::move(hardware_version)),
          software_version(std::move(software_version)),
          software_vcs_revision_id(software_vcs_revision_id),
          registers_list(std::move(registers_list)) {
        std::byte* buffer = cyphal_bss_buffer;
        auto provider = G4CAN::create_bss<O1Allocator>(
            &buffer,
            hfdcan,
            node_id,
            QUEUE_SIZE,
            get_utilities(),
            cyphal_queue_buffer
        );
        attach_provider(provider, destroy_provider<G4CAN>);
    }

    ~EmbeddedCyphal() override {
        node_info_reader.reset();
        registers_handler.reset();
        clear_callback_subscriptions();
        detach_provider();
    }

    /// Set the mode advertised in the next heartbeat using a uavcan.node.Mode value.
    void set_mode(uint8_t mode) { _mode = mode; }

    /// Set the health advertised in the next heartbeat using a uavcan.node.Health value.
    void set_status(uint8_t status) { _health_status = status; }

    /// Call frequently from the main loop to service CAN, application reporting and heartbeat
    /// publication.
    __attribute__((hot, flatten)) void cyphal_loop() {
        if (_is_cyphal_on) {
            loop();
        }
        if (_is_cyphal_on) {
            millis_t current_t = millis_32();
            in_loop_reporting(current_t);

            static millis_t heartbeat_time = 0;
            EACH_N(current_t, heartbeat_time, 1000, { heartbeat(); })
        }

        if (_delay_cyphal_until_millis != 0 && _delay_cyphal_until_millis <= millis_32()) {
            restart_cyphal();
        }
    }

    /// Override to configure receive filters and install application subscriptions before FDCAN
    /// starts.
    virtual void setup_subscriptions() {
        HAL_FDCAN_ConfigGlobalFilter(
            this->hfdcan,
            FDCAN_REJECT,
            FDCAN_REJECT,
            FDCAN_REJECT_REMOTE,
            FDCAN_REJECT_REMOTE
        );
    }

    // NOTE: <current_t> parameter required by the interface, but not used in this implementation
    /// Override for periodic publishing. The argument is the current millisecond counter.
    virtual void in_loop_reporting(millis_t current_t) {
    }

    /// Install subscriptions, start FDCAN and enter operational mode. Call once after constructing
    /// with make_cyphal().
    void begin() {
        finish_cyphal_setup();
        set_mode(uavcan_node_Mode_1_0_OPERATIONAL);
    }
};

#ifdef ARDUINO
/// Arduino STM32 node. Pass the number of application registers as the template argument.
template <size_t REGISTERS_COUNT = 0>
class ArduinoCyphal : public EmbeddedCyphal<128, 500, REGISTERS_COUNT> {
private:
    using Base = EmbeddedCyphal<128, 500, REGISTERS_COUNT>;

public:
    /// Use an initialized FDCAN handle and a distinct node ID. Supply a node name and register
    /// table as needed.
    explicit ArduinoCyphal(
        FDCAN_HandleTypeDef* hfdcan,
        CanardNodeID node_id,
        std::string name = "org.voltbro.arduino.node",
        std::array<RegisterDefinition, REGISTERS_COUNT> registers_list = {}
    )
        : Base(hfdcan, node_id, std::move(name), std::move(registers_list)) {}

    /// Accept data frames in RX FIFO 0. Call this base implementation before adding sketch
    /// subscriptions.
    void setup_subscriptions() override {
        HAL_IMPORTANT(HAL_FDCAN_ConfigGlobalFilter(
            this->hfdcan,
            FDCAN_ACCEPT_IN_RX_FIFO0,
            FDCAN_ACCEPT_IN_RX_FIFO0,
            FDCAN_REJECT_REMOTE,
            FDCAN_REJECT_REMOTE
        ));
    }
};
#undef millis_t
#undef micros_t
#undef millis_32
#undef micros_64
#endif

#endif
