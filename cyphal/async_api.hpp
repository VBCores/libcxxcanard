#pragma once

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#if defined(__cpp_impl_coroutine) && __has_include(<coroutine>)
#include <coroutine>
#endif

#include "cyphal/node/registers_utils.hpp"

/// Choose where Linux async continuations run. Ordinary subscription callbacks still run on the RX
/// thread.
enum class AsyncDispatch : uint8_t {
    Automatic,  ///< Run continuations on a dedicated worker.
    Manual      ///< Run continuations in poll() on the calling thread.
};

/// State of a service call or register operation. Only Pending can change.
enum class RequestStatus : uint8_t {
    Pending,    ///< Queued or awaiting a reply.
    Success,    ///< A result is available.
    Timeout,    ///< The request deadline expired.
    Cancelled,  ///< The caller cancelled the operation or destroyed the client.
    Busy,       ///< Queue full, response port occupied or next transfer ID temporarily reserved.
    TransportError,   ///< Serialization or transmit enqueue failed.
    InvalidArgument,  ///< Invalid address, conflicting service type, invalid name or oversized
                      ///< string.
    InvalidResponse   ///< The returned register type, size or permissions do not match the request.
};

namespace cyphal_async_detail {
using Clock = std::chrono::steady_clock;
using Timeout = std::chrono::microseconds;
using Key = std::pair<CanardPortID, CanardNodeID>;

struct Pending {
    Clock::time_point deadline;
    RequestStatus status = RequestStatus::Pending;
    std::function<bool(CanardTransferID&, uint64_t)> send;
    std::function<bool(const void*)> receive;
    bool attached = false;
    std::function<void()> continuation;
};

template <class T>
struct Result : Pending {
    std::optional<T> value;
};

// One request on the wire per (service, server). FIFO order matters for register writes.
struct Session {
    CanardTransferID next = 0;
    std::optional<CanardTransferID> active;
    std::map<CanardTransferID, Clock::time_point> quarantine;
    std::deque<std::shared_ptr<Pending>> queue;
};

struct Context {
    std::mutex mutex;
    std::condition_variable changed;
    std::map<Key, Session> sessions;
    std::deque<std::shared_ptr<Pending>> completed;
    bool stopped = false;
    bool automatic = false;

    // All state transitions run under mutex. Continuations always run outside the lock.
    void finish(const std::shared_ptr<Pending>& op, RequestStatus status) {
        op->status = status;
        if (op->continuation) {
            completed.push_back(op);
        }
        changed.notify_all();
    }

    void advance(Session& session) {
        auto& queue = session.queue;
        if (queue.empty() && session.quarantine.empty()) {
            return;
        }
        const auto now = Clock::now();
        for (auto it = session.quarantine.begin(); it != session.quarantine.end();) {
            if (it->second <= now) {
                it = session.quarantine.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = queue.begin(); it != queue.end();) {
            auto& op = *it;
            if (op->status == RequestStatus::Pending && now >= op->deadline) {
                finish(op, RequestStatus::Timeout);
            }
            if (op->status == RequestStatus::Pending) {
                ++it;
                continue;
            }
            if (it == queue.begin() && session.active) {
                if (op->status == RequestStatus::Timeout ||
                    op->status == RequestStatus::Cancelled) {
                    // A late response has no generation number. Keep this ID out of circulation.
                    const auto until =
                        op->deadline + Timeout(CANARD_DEFAULT_TRANSFER_ID_TIMEOUT_USEC);
                    if (until > now) {
                        session.quarantine[*session.active] = until;
                    }
                }
                session.active.reset();
            }
            it = queue.erase(it);
        }
        while (!queue.empty() && !session.active) {
            auto& op = queue.front();
            if (session.quarantine.count(session.next)) {
                finish(op, RequestStatus::Busy);
            } else {
                const auto id = session.next;
                const auto remaining = std::chrono::ceil<Timeout>(op->deadline - Clock::now());
                if (remaining.count() <= 0) {
                    finish(op, RequestStatus::Timeout);
                } else if (op->send(session.next, remaining.count())) {
                    session.active = id;
                    op->send = {};
                    return;
                } else {
                    finish(op, RequestStatus::TransportError);
                }
            }
            queue.pop_front();
        }
    }

    [[nodiscard]] Clock::time_point next_deadline() const {
        auto deadline = Clock::time_point::max();
        for (const auto& entry : sessions) {
            // A queued request may have a shorter timeout than the active one.
            for (const auto& op : entry.second.queue) {
                deadline = std::min(deadline, op->deadline);
            }
            for (const auto& item : entry.second.quarantine) {
                deadline = std::min(deadline, item.second);
            }
        }
        return deadline;
    }

    // One bounded batch for poll(), or sleep between batches on the dispatch thread.
    void dispatch(bool worker) {
        std::unique_lock lock(mutex);
        while (!stopped && automatic == worker) {
            for (auto& entry : sessions) {
                advance(entry.second);
            }
            if (worker && completed.empty()) {
                const auto deadline = next_deadline();
                if (deadline == Clock::time_point::max()) {
                    changed.wait(lock);
                } else {
                    changed.wait_until(lock, deadline);
                }
                continue;
            }
            auto count = completed.size();
            while (count-- && !stopped && automatic == worker && !completed.empty()) {
                {
                    auto op = std::move(completed.front());
                    completed.pop_front();
                    auto callback = std::move(op->continuation);
                    lock.unlock();
                    callback();
                }
                lock.lock();
            }
            if (!worker) {
                return;
            }
        }
    }
};
}  // namespace cyphal_async_detail

/// Result of an asynchronous operation. T is the response payload or the requested register value.
/// Copies share one result and at most one continuation.
template <class T>
class CyphalFuture {
    friend class CyphalAsync;
    using Clock = cyphal_async_detail::Clock;
    std::shared_ptr<cyphal_async_detail::Context> context;
    std::shared_ptr<cyphal_async_detail::Result<T>> op;
    cyphal_async_detail::Session* session = nullptr;

    explicit CyphalFuture(std::shared_ptr<cyphal_async_detail::Context> state)
        : context(std::move(state)), op(std::make_shared<cyphal_async_detail::Result<T>>()) {}

    [[nodiscard]] std::future_status wait_until(Clock::time_point limit) const {
        std::unique_lock lock(context->mutex);
        while (op->status == RequestStatus::Pending) {
            context->advance(*session);
            if (op->status != RequestStatus::Pending) {
                break;
            }
            if (Clock::now() >= limit) {
                return std::future_status::timeout;
            }
            context->changed.wait_until(
                lock,
                std::min({limit, op->deadline, session->queue.front()->deadline})
            );
        }
        return std::future_status::ready;
    }

public:
    /// Report the current outcome, accounting for an elapsed deadline.
    [[nodiscard]] RequestStatus status() const {
        std::lock_guard lock(context->mutex);
        if (op->status == RequestStatus::Pending) {
            context->advance(*session);
        }
        return op->status;
    }

    /// Return true for any terminal status, including a failure or cancellation.
    [[nodiscard]] bool ready() const { return status() != RequestStatus::Pending; }

    /// Wait up to duration in microseconds. A wait timeout does not cancel the underlying request.
    /// A ready result may still represent a failed operation. Check status() or get().
    [[nodiscard]] std::future_status wait_for(std::chrono::microseconds duration) const {
        return wait_until(Clock::now() + duration);
    }

    /// Wait for completion or the request deadline. Return an empty optional on failure.
    /// In manual mode, call loop() until ready() before calling get().
    [[nodiscard]] std::optional<T> get() const {
        static_cast<void>(wait_until(Clock::time_point::max()));
        return op->value;
    }

    /// Return true if this call cancelled the pending request. An already transmitted write may
    /// still take effect.
    // Cancellation is useful even when the caller ignores whether it won the race.
    // NOLINTNEXTLINE(modernize-use-nodiscard)
    bool cancel() const {
        std::lock_guard lock(context->mutex);
        if (op->status != RequestStatus::Pending) {
            return false;
        }
        context->finish(
            op,
            Clock::now() < op->deadline ? RequestStatus::Cancelled : RequestStatus::Timeout
        );
        context->advance(*session);
        return op->status == RequestStatus::Cancelled;
    }

    /// Schedule one callback accepting an optional result and optionally a RequestStatus.
    /// Completion runs in the selected dispatch mode, even for an already completed request.
    /// @throws std::logic_error if a continuation is attached or the client is stopped.
    template <class F>
    void then(F callback) const {
        std::lock_guard lock(context->mutex);
        if (context->stopped || op->attached) {
            throw std::logic_error("Invalid Cyphal continuation");
        }
        op->continuation = [ptr = op.get(), fn = std::move(callback)]() mutable {
            if constexpr (std::is_invocable_v<F&, const std::optional<T>&, RequestStatus>) {
                fn(std::as_const(ptr->value), ptr->status);
            } else {
                fn(std::as_const(ptr->value));
            }
        };
        op->attached = true;
        if (op->status != RequestStatus::Pending) {
            context->completed.push_back(op);
            context->changed.notify_all();
        }
    }

#if defined(__cpp_lib_coroutine)
    /// C++20 only. Await the optional result. Keep the coroutine alive until completion.
    /// A suspended coroutine resumes on the dispatch thread.
    auto operator co_await() const {
        struct Awaiter {
            CyphalFuture future;
            // Serialize frame destruction with dispatch. An abandoned continuation then becomes a
            // no-op.
            std::shared_ptr<int> alive = std::make_shared<int>(0);
            [[nodiscard]] bool await_ready() const { return future.ready(); }
            void await_suspend(std::coroutine_handle<> handle) {
                future.then([handle, token = std::weak_ptr<int>(alive)](const auto&) {
                    if (token.lock()) {
                        handle.resume();
                    }
                });
            }
            std::optional<T> await_resume() const { return future.get(); }
        };
        return Awaiter{*this};
    }
#endif
};

/// Client for typed services and registers. Requires C++17 and dynamic allocation. Excluded from
/// Arduino. Timeout arguments accept std::chrono durations convertible to microseconds. Destroying
/// the client cancels pending requests and discards undelivered callbacks.
class CyphalAsync : public CyphalInterface {
    using Clock = cyphal_async_detail::Clock;
    using Timeout = cyphal_async_detail::Timeout;
#ifdef __linux__
    std::thread dispatcher;
#endif
    std::shared_ptr<cyphal_async_detail::Context> context =
        std::make_shared<cyphal_async_detail::Context>();
    std::map<CanardPortID, const void*> ports;

    template <class Request>
    inline static constexpr char type_id = 0;

    void receive(const void* response, const CanardRxTransfer& transfer) {
        std::lock_guard lock(context->mutex);
        const auto& meta = transfer.metadata;
        if (context->stopped) {
            return;
        }
        auto it = context->sessions.find({meta.port_id, meta.remote_node_id});
        if (it == context->sessions.end()) {
            return;
        }
        auto& session = it->second;
        if (session.active != meta.transfer_id) {
            if (session.quarantine.erase(meta.transfer_id) && session.next == meta.transfer_id) {
                forget_response(transfer);
            }
            return;
        }
        // Even when RX notices the timeout first, the response has already arrived.
        session.active.reset();
        auto& op = session.queue.front();
        if (Clock::now() >= op->deadline) {
            context->finish(op, RequestStatus::Timeout);
        } else {
            context->finish(
                op,
                op->receive(response) ? RequestStatus::Success : RequestStatus::InvalidResponse
            );
        }
        context->advance(session);
    }

    template <class T, class Request, class Decode>
    CyphalFuture<T> submit(
        CanardNodeID node,
        CanardPortID port,
        const Request& request,
        Timeout timeout,
        Decode decode
    ) {
        using Response = typename CyphalServiceTraits<Request>::Response;
        CyphalFuture<T> future(context);
        auto& op = *future.op;
        if (timeout <= Timeout::zero()) {
            op.status = RequestStatus::Timeout;
            return future;
        }
        op.deadline = Clock::now() + timeout;
        std::lock_guard lock(context->mutex);
        if (context->stopped) {
            op.status = RequestStatus::Cancelled;
            return future;
        }
        if (node > CANARD_NODE_ID_MAX || port > CANARD_SERVICE_ID_MAX) {
            op.status = RequestStatus::InvalidArgument;
            return future;
        }
        auto it = ports.find(port);
        if (it == ports.end()) {
            if (has_subscription(port, CanardTransferKindResponse)) {
                op.status = RequestStatus::Busy;
                return future;
            }
            subscribe<Response>(
                port,
                CanardTransferKindResponse,
                [this](const Response& msg, CanardRxTransfer* transfer) {
                    receive(&msg, *transfer);
                }
            );
            ports.emplace(port, &type_id<Request>);
        } else if (it->second != &type_id<Request>) {
            op.status = RequestStatus::InvalidArgument;
            return future;
        }

        auto& session = context->sessions[{port, node}];
        future.session = &session;
        context->advance(session);
        if (session.queue.size() >= CANARD_TRANSFER_ID_MAX + 1U) {
            op.status = RequestStatus::Busy;
            return future;
        }
        op.send = [this, request, port, node](CanardTransferID& id, uint64_t remaining) {
            return try_send_request(&request, port, &id, node, remaining);
        };
        op.receive = [&op, decode](const void* data) {
            op.value = decode(*static_cast<const Response*>(data));
            return op.value.has_value();
        };
        session.queue.push_back(future.op);
        context->advance(session);
        context->changed.notify_all();
        return future;
    }

public:
    using CyphalInterface::CyphalInterface;

    /// Create a shared async client. Supply the local node ID, CAN interface, transmit capacity in
    /// frames and utilities.
    template <class Provider, class Allocator, class... Args>
    static std::shared_ptr<CyphalAsync> create_heap(
        CanardNodeID node,
        typename Provider::Handler handler,
        size_t capacity,
        Args&&... args,
        const UtilityConfig& config
    ) {
        return create_heap_impl<CyphalAsync, Provider, Allocator, Args...>(
            node,
            handler,
            capacity,
            std::forward<Args>(args)...,
            config
        );
    }

    /// Construct in caller-owned storage sized for the allocator, provider and CyphalAsync.
    /// Async operations still require dynamic memory.
    template <class Provider, class Allocator, class... Args>
    static CyphalAsync* create_bss(
        std::byte* buffer,
        CanardNodeID node,
        typename Provider::Handler handler,
        size_t capacity,
        const UtilityConfig& config,
        Args&&... args
    ) {
        return create_bss_impl<CyphalAsync, Provider, Allocator, Args...>(
            buffer,
            node,
            handler,
            capacity,
            config,
            std::forward<Args>(args)...
        );
    }

    ~CyphalAsync() override {
        std::unique_lock lock(context->mutex);
        context->stopped = true;
        for (auto& entry : context->sessions) {
            auto& session = entry.second;
            for (auto& op : session.queue) {
                op->status = RequestStatus::Cancelled;
            }
            session.active.reset();
        }
        context->changed.notify_all();
        lock.unlock();
#ifdef __linux__
        stop_all_threads();
#endif
        // Detach captures outside the lock, including callbacks that own their own future.
        for (auto& entry : context->sessions) {
            for (auto& op : entry.second.queue) {
                op->continuation = {};
            }
            entry.second.queue.clear();
        }
        for (auto& op : context->completed) {
            op->continuation = {};
        }
        context->completed.clear();
    }

    /// Process deadlines and dispatch one batch of ready callbacks on the calling thread.
    /// Use with manual dispatch. This call alone does not receive or transmit CAN frames.
    void poll() {
        auto state = context;
        state->dispatch(false);
    }

    /// Service CAN and dispatch completions in one pass. Repeat in manual mode without background
    /// workers.
    void loop() override {
#ifdef __linux__
        using namespace std::chrono;
        int wait_ms = 0;
        if (!has_unsent_frames()) {
            std::lock_guard lock(context->mutex);
            if (context->completed.empty()) {
                const auto until =
                    std::min(context->next_deadline(), Clock::now() + milliseconds(CAN_RX_WAIT_MS));
                wait_ms = std::max(0, int(ceil<milliseconds>(until - Clock::now()).count()));
            }
        }
        loop_for(wait_ms);
#else
        CyphalInterface::loop();
#endif
        poll();
    }

#ifdef __linux__
    /// Start Linux transport and automatic completion dispatch. The transmit delay is in
    /// microseconds.
    void start_threads(uint64_t tx_delay_micros = CAN_TX_DELAY_US) override {
        start_threads(tx_delay_micros, AsyncDispatch::Automatic);
    }

    /// Start Linux transport with a transmit delay in microseconds. In Manual mode call poll() from
    /// an application timer.
    void start_threads(uint64_t tx_delay_micros, AsyncDispatch mode) {
        if (dispatcher.joinable()) {
            throw std::logic_error("Cyphal dispatcher still running");
        }
        CyphalInterface::start_threads(tx_delay_micros);
        if (mode == AsyncDispatch::Manual) {
            return;
        }
        try {
            std::lock_guard lock(context->mutex);
            dispatcher = std::thread([state = context] { state->dispatch(true); });
            context->automatic = true;
        } catch (...) {
            CyphalInterface::stop_all_threads();
            throw;
        }
    }

    /// Stop workers from the control thread before switching modes. Pending deadlines continue to
    /// run.
    void stop_all_threads() override {
        {
            std::lock_guard lock(context->mutex);
            context->automatic = false;
            context->changed.notify_all();
        }
        if (dispatcher.joinable()) {
            // A callback may release the last owner. The worker holds only the context.
            if (dispatcher.get_id() != std::this_thread::get_id()) {
                dispatcher.join();
            } else if (context->stopped) {
                dispatcher.detach();
            }
        }
        CyphalInterface::stop_all_threads();
    }
#endif

    /// Queue a typed request and return a future for the generated response type.
    /// @param node Server node ID.
    /// @param port Service ID. Use one request type per port and leave its response subscription to
    /// this client.
    /// @param request Payload copied before returning.
    /// @param timeout Total time budget including queueing. Up to 32 requests per server and port
    /// run in order.
    template <class Request>
    auto call_service(
        CanardNodeID node,
        CanardPortID port,
        const Request& request,
        std::chrono::microseconds timeout
    ) {
        using Response = typename CyphalServiceTraits<Request>::Response;
        return submit<Response>(node, port, request, timeout, [](const Response& msg) {
            return msg;
        });
    }

    /// Use the fixed service ID defined by the request type. The timeout includes time in the
    /// queue.
    template <class Request>
    auto
    call_service(CanardNodeID node, const Request& request, std::chrono::microseconds timeout) {
        return call_service(node, CyphalServiceTraits<Request>::port_id, request, timeout);
    }

    /// Read one bool, float, int32_t, uint32_t or std::string. Names must contain 1 to 255 bytes
    /// without NUL. A missing register, wrong type or non-scalar numeric value yields
    /// InvalidResponse.
    template <class T>
    CyphalFuture<T>
    read_register(CanardNodeID node, std::string_view name, std::chrono::microseconds timeout) {
        return access<T>(node, name, nullptr, timeout);
    }

    /// Write a scalar or a string of up to 256 bytes. Return the actual value reported by the
    /// server. A read-only register yields InvalidResponse. After a timeout, read back before
    /// retrying.
    template <class T>
    auto write_register(
        CanardNodeID node,
        std::string_view name,
        const T& value,
        std::chrono::microseconds timeout
    ) {
        if constexpr (std::is_convertible_v<const T&, std::string_view>) {
            std::string text(value);
            return access(node, name, &text, timeout);
        } else {
            return access(node, name, &value, timeout);
        }
    }

private:
    template <class T>
    CyphalFuture<T>
    access(CanardNodeID node, std::string_view name, const T* value, Timeout timeout) {
        RegisterAccessRequest request{};
        if (name.empty() || name.size() > sizeof(request.name.name.elements) ||
            name.find('\0') != std::string_view::npos) {
            return invalid<T>();
        }
        request.name.name.count = name.size();
        std::memcpy(std::data(request.name.name.elements), name.data(), name.size());
        if (value) {
            if constexpr (std::is_same_v<T, std::string>) {
                if (value->size() > uavcan_primitive_String_1_0_value_ARRAY_CAPACITY_) {
                    return invalid<T>();
                }
            }
            cyphal_register::write(request.value, *value);
        }
        return submit<T>(
            node,
            CyphalServiceTraits<RegisterAccessRequest>::port_id,
            request,
            timeout,
            [write = value != nullptr](const RegisterAccessResponse& response) -> std::optional<T> {
                if (write && !response._mutable) {
                    return {};
                }
                T result{};
                if (cyphal_register::read(response.value, result, true)) {
                    return result;
                }
                return {};
            }
        );
    }

    template <class T>
    CyphalFuture<T> invalid() {
        CyphalFuture<T> result(context);
        result.op->status = RequestStatus::InvalidArgument;
        return result;
    }
};
