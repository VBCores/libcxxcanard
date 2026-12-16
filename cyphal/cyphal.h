#pragma once

#include <memory>
#include <thread>
#include <unistd.h>
#include <atomic>
#include <type_traits>
#include <vector>

#include "cyphal/definitions.h"
#include "cyphal/interfaces.h"
#include "cyphal/types.hpp"
#include "providers/provider.h"

constexpr uint64_t DEFAULT_TIMEOUT_MICROS = 1000000;  // 1 sec

/**
 * Основной класс со всей функциональностью. Это единственный класс непостредственно из этой библиотеки, экземплляр которого надо создать.
 */
using TransferListener = IListener<CanardRxTransfer*>;

inline void delete_provider(AbstractCANProvider* provider) {
    delete provider;
}

template <class T>
void destroy_provider(AbstractCANProvider* provider) {
    static_cast<T*>(provider)->~T();
}

using ProviderPtr = std::unique_ptr<AbstractCANProvider, void (*)(AbstractCANProvider*)>;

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

    int32_t enqueue(const CanardTransferMetadata& metadata, size_t size, const void* payload,
                    CanardMicrosecond deadline) const;
    void check_push(int32_t result, const CanardTransferMetadata& metadata) const;
    template <typename T>
    int32_t enqueue_transfer(const T* obj, const CanardTransferMetadata& metadata, uint64_t timeout_delta) const;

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
        auto interface = new (interface_ptr) Interface(
            node_id,
            config,
            provider,
            destroy_provider<Provider>
        );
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
        auto interface = std::shared_ptr<Interface>(
            new Interface(node_id, config, nullptr)
        );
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
    /**
     * Конструктор, позволяющий самому инициализировать AbstractCANProvider.
     * Не рекомендуется к использованию, **всегда** предпочитайте `create_bss` / `create_heap`.
    */
    CyphalInterface(
        CanardNodeID node_id,
        const UtilityConfig& config,
        AbstractCANProvider* provider,
        ProviderPtr::deleter_type provider_deleter = delete_provider
    )
        : node_id(node_id), utilities(config), provider(provider, provider_deleter)
        {};
    virtual ~CyphalInterface();

    /**
     * Инициализировать CyphalInterface в глобальной памяти (.bss), не использует кучу.
     *
     * @param buffer Буффер размера `sizeof(CyphalInterface) + sizeof(выбранный_провайдер) + sizeof(выбранный_аллокатор)`
     * @param node_id ID текущей ноды
     * @param handler Низкоуровневый интерфейс CAN. Для linux просто строка "can0"/"can1". Для stm32 - обычно `&hfdcan1`.
     * @param queue_len Размер очереди сообщений
     * @param args Variadic параметры, которые будут переданы в provider.
     * @param config Ссылка на UtilityConfig.
    */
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
            buffer, node_id, handler, queue_len, config, std::forward<Args>(args)...);
    }
    /**
     * Инициализировать CyphalInterface на куче. Гораздо удобнее чем .bss, выделяет память только на старте программы и столько же сколько и `create_bss`,
     * поэтому если можете пользоваться кучей - пользуйтесь этим методом.
     *
     * @param node_id ID текущей ноды
     * @param handler Низкоуровневый интерфейс CAN. Для linux просто строка "can0"/"can1". Для stm32 - обычно `&hfdcan1`.
     * @param queue_len Размер очереди сообщений
     * @param args Variadic параметры, которые будут переданы в provider.
     * @param config Ссылка на UtilityConfig.
    */
    template <typename Provider, class Allocator, class... Args>
    static std::shared_ptr<CyphalInterface> create_heap(
        CanardNodeID node_id,
        typename Provider::Handler handler,
        size_t queue_len,
        Args&&... args,
        const UtilityConfig& config
    ) {
        return create_heap_impl<CyphalInterface, Provider, Allocator, Args...>(
            node_id, handler, queue_len, std::forward<Args>(args)..., config);
    }

    const UtilityConfig& get_utilities() const {
        return utilities;
    }
    /**
     * Проверка, инициализирован ли интерфейс (должна быть всегда `true`, если вы использовали `create_...`).
    */
    bool is_up() { return bool(provider); }
    /**
    * Количество FDCAN-сообщений в очереди на отправку.
    */
    size_t queue_size() {
        provider->lock_canard();
        size_t answer = provider->queue.size;
        provider->unlock_canard();
        return answer;
    }
    /**
    * Очистить очередь на отправку
    */
    void clear_queue() {
        provider->clear_queue();
    }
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
    /**
    * Есть ли еще не отправленные фреймы?
    */
    bool has_unsent_frames() {
        if (!provider) {
            return false;
        }
        provider->lock_canard();
        bool answer = canardTxPeek(&provider->queue) != nullptr;
        provider->unlock_canard();
        return answer;
    }
    /**
    * Прокрутить логику обработки исходящих сообщений *один раз*.
    */
    void process_tx_once() {  // needed for finalization of the whole program
        if (!provider) {
            return;
        }
        provider->process_canard_tx();
    }

    void process_canard_rx(bool all=true) { provider->process_canard_rx(all); }
    void process_canard_tx(bool all = true) { provider->process_canard_tx(all); }
    void update_fdcan_status() { provider->update_fdcan_status(); }

    /**
    * Обрабатывать входящие/исходящие сообщения. НЕ бесконечный цикл, характерное использование:
    * ```
    * while (...) {
    *   interface->loop();
    * }
    * ```
    */
    virtual void loop();
#ifdef __linux__
    virtual void start_threads(uint64_t tx_delay_micros = 50);
    virtual void stop_all_threads();
#endif

    void push(
        CanardMicrosecond tx_deadline_usec,
        const CanardTransferMetadata* metadata,
        size_t payload_size,
        const void* payload
    ) const;
    bool has_subscription(CanardPortID port_id, CanardTransferKind kind) const;
    void unsubscribe(CanardPortID port_id, CanardTransferKind kind);
    // TEMPLATES
    template <typename CyphalPayload>
    void subscribe(
        CanardPortID port_id,
        CanardTransferKind kind,
        CanardRxSubscription* subscription
    );
    template <typename Func>
    void subscribe(CanardPortID port_id, Func&& callback);
    template <typename Func>
    void subscribe(CanardPortID port_id, CanardTransferKind kind, Func&& callback);
    template <typename CyphalPayload, typename Func>
    void subscribe(CanardPortID port_id, Func&& callback);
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

    /**
    * Поставить одно сообщение в очередь на отправку.
    *
    * @param obj Указатель на сообщение (cyphal-структура)
    * @param port PortID назначения
    * @param transfer_id TransferID - отдельные для каждого port и не забывайте инкрементировать!
    * @param timeout_delta Таймаут отправки в нс - по умочанию 1с
    * @param priority Приоритет сообщения
    */
    template <typename ObjType>
    inline void send_msg(
        ObjType* obj,
        CanardPortID port,
        CanardTransferID* transfer_id,
        uint64_t timeout_delta = DEFAULT_TIMEOUT_MICROS,
        CanardPriority priority = CanardPriorityNominal
    ) const;
    /**
    * Отправить ответ на запрос.
    *
    * @param obj Указатель на сообщение (cyphal-структура)
    * @param transfer Структура CanardRxTransfer **полученная вместе с запросом**
    * @param timeout_delta Таймаут отправки в нс - по умочанию 1с
    */
    template <typename ObjType>
    inline void send_response(
        ObjType* obj,
        CanardRxTransfer* transfer,
        uint64_t timeout_delta = DEFAULT_TIMEOUT_MICROS
    ) const;
    /**
    * Отправить запрос
    *
    * @param obj Указатель на сообщение (cyphal-структура)
    * @param port PortID назначения
    * @param transfer_id TransferID - отдельные для каждого port и не забывайте инкрементировать!
    * @param to_node_id NodeID узла назначения
    * @param timeout_delta Таймаут отправки в нс - по умочанию 1с
    * @param priority Приоритет сообщения
    */
    template <typename ObjType>
    inline void send_request(
        ObjType* obj,
        CanardPortID port,
        CanardTransferID* transfer_id,
        CanardNodeID to_node_id,
        uint64_t timeout_delta = DEFAULT_TIMEOUT_MICROS,
        CanardPriority priority = CanardPriorityNominal
    ) const;

    /// True only if the entire request was enqueued. Failure does not consume an ID.
    template <typename T>
    bool try_send_request(const T* obj, CanardPortID port, CanardTransferID* transfer_id,
                          CanardNodeID target, uint64_t timeout_delta = DEFAULT_TIMEOUT_MICROS,
                          CanardPriority priority = CanardPriorityNominal) const {
        const CanardTransferMetadata metadata{priority, CanardTransferKindRequest, port, target, *transfer_id};
        if (enqueue_transfer(obj, metadata, timeout_delta) <= 0) return false;
        *transfer_id = (*transfer_id + 1U) & CANARD_TRANSFER_ID_MAX;
        return true;
    }

    template <typename CyphalPayload>
    inline void deserialize_transfer(CyphalPayload* obj, CanardRxTransfer* transfer)
        const;
};

template <typename T, typename... Args>
std::shared_ptr<T> make_cyphal(Args&&... args) {
    static_assert(
        std::is_base_of<CyphalInterface, T>::value,
        "make_cyphal<T>() requires T to derive from CyphalInterface"
    );
    return std::shared_ptr<T>(new T(std::forward<Args>(args)...));
}

#include "cyphal.tpp"
