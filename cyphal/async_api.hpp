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

enum class AsyncDispatch { Automatic, Manual };

enum class RequestStatus {
    Pending, Success, Timeout, Cancelled, Busy, TransportError, InvalidArgument, InvalidResponse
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

template<class T>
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
        if (op->continuation) completed.push_back(op);
        changed.notify_all();
    }

    void advance(Session& session) {
        auto& queue = session.queue;
        if (queue.empty() && session.quarantine.empty()) return;
        const auto now = Clock::now();
        for (auto it = session.quarantine.begin(); it != session.quarantine.end();) {
            if (it->second <= now) it = session.quarantine.erase(it);
            else ++it;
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
                if (op->status == RequestStatus::Timeout || op->status == RequestStatus::Cancelled) {
                    // A late response has no generation number. Keep this ID out of circulation.
                    const auto until = op->deadline + Timeout(CANARD_DEFAULT_TRANSFER_ID_TIMEOUT_USEC);
                    if (until > now) session.quarantine[*session.active] = until;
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

    Clock::time_point next_deadline() const {
        auto deadline = Clock::time_point::max();
        for (const auto& entry : sessions) {
            // A queued request may have a shorter timeout than the active one.
            for (const auto& op : entry.second.queue) deadline = std::min(deadline, op->deadline);
            for (const auto& item : entry.second.quarantine) deadline = std::min(deadline, item.second);
        }
        return deadline;
    }

    // One bounded batch for poll(), or sleep between batches on the dispatch thread.
    void dispatch(bool worker) {
        std::unique_lock lock(mutex);
        while (!stopped && automatic == worker) {
            for (auto& entry : sessions) advance(entry.second);
            if (worker && completed.empty()) {
                const auto deadline = next_deadline();
                if (deadline == Clock::time_point::max()) changed.wait(lock);
                else changed.wait_until(lock, deadline);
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
            if (!worker) return;
        }
    }
};
}  // namespace cyphal_async_detail

template<class T>
class CyphalFuture {
    friend class CyphalAsync;
    using Clock = cyphal_async_detail::Clock;
    std::shared_ptr<cyphal_async_detail::Context> context;
    std::shared_ptr<cyphal_async_detail::Result<T>> op;
    cyphal_async_detail::Session* session = nullptr;

    explicit CyphalFuture(std::shared_ptr<cyphal_async_detail::Context> state)
        : context(std::move(state)), op(std::make_shared<cyphal_async_detail::Result<T>>()) {}

    std::future_status wait_until(Clock::time_point limit) const {
        std::unique_lock lock(context->mutex);
        while (op->status == RequestStatus::Pending) {
            context->advance(*session);
            if (op->status != RequestStatus::Pending) break;
            if (Clock::now() >= limit) return std::future_status::timeout;
            context->changed.wait_until(lock, std::min({limit, op->deadline, session->queue.front()->deadline}));
        }
        return std::future_status::ready;
    }

public:
    RequestStatus status() const {
        std::lock_guard lock(context->mutex);
        if (op->status == RequestStatus::Pending) context->advance(*session);
        return op->status;
    }

    bool ready() const { return status() != RequestStatus::Pending; }

    std::future_status wait_for(cyphal_async_detail::Timeout duration) const {
        return wait_until(Clock::now() + duration);
    }

    std::optional<T> get() const {
        wait_until(Clock::time_point::max());
        return op->value;
    }

    bool cancel() const {
        std::lock_guard lock(context->mutex);
        if (op->status != RequestStatus::Pending) return false;
        context->finish(op, Clock::now() < op->deadline ? RequestStatus::Cancelled : RequestStatus::Timeout);
        context->advance(*session);
        return op->status == RequestStatus::Cancelled;
    }

    // One continuation, dispatched by the selected mode. Accepts (optional<T>) or (optional<T>, RequestStatus).
    template<class F>
    void then(F callback) const {
        std::lock_guard lock(context->mutex);
        if (context->stopped || op->attached) throw std::logic_error("Invalid Cyphal continuation");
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
    auto operator co_await() const {
        struct Awaiter {
            CyphalFuture future;
            // Serialize frame destruction with dispatch. An abandoned continuation then becomes a no-op.
            std::shared_ptr<int> alive = std::make_shared<int>(0);
            bool await_ready() const { return future.ready(); }
            void await_suspend(std::coroutine_handle<> handle) {
                future.then([handle, token = std::weak_ptr<int>(alive)](const auto&) {
                    if (token.lock()) handle.resume();
                });
            }
            std::optional<T> await_resume() const { return future.get(); }
        };
        return Awaiter{*this};
    }
#endif
};

class CyphalAsync : public CyphalInterface {
    using Clock = cyphal_async_detail::Clock;
    using Timeout = cyphal_async_detail::Timeout;
#ifdef __linux__
    std::thread dispatcher;
#endif
    std::shared_ptr<cyphal_async_detail::Context> context = std::make_shared<cyphal_async_detail::Context>();
    std::map<CanardPortID, const void*> ports;

    template<class Request>
    inline static constexpr char type_id = 0;

    void receive(const void* response, const CanardRxTransfer& transfer) {
        std::lock_guard lock(context->mutex);
        const auto& meta = transfer.metadata;
        if (context->stopped) return;
        auto it = context->sessions.find({meta.port_id, meta.remote_node_id});
        if (it == context->sessions.end()) return;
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
            context->finish(op, op->receive(response) ? RequestStatus::Success : RequestStatus::InvalidResponse);
        }
        context->advance(session);
    }

    template<class T, class Request, class Decode>
    CyphalFuture<T> submit(CanardNodeID node, CanardPortID port, const Request& request,
                           Timeout timeout, Decode decode) {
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
            subscribe<Response>(port, CanardTransferKindResponse,
                [this](const Response& msg, CanardRxTransfer* transfer) { receive(&msg, *transfer); });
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

    template<class Provider, class Allocator, class... Args>
    static std::shared_ptr<CyphalAsync> create_heap(
        CanardNodeID node, typename Provider::Handler handler, size_t capacity,
        Args&&... args, const UtilityConfig& config
    ) {
        return create_heap_impl<CyphalAsync, Provider, Allocator, Args...>(
            node, handler, capacity, std::forward<Args>(args)..., config);
    }

    template<class Provider, class Allocator, class... Args>
    static CyphalAsync* create_bss(
        std::byte* buffer, CanardNodeID node, typename Provider::Handler handler,
        size_t capacity, const UtilityConfig& config, Args&&... args
    ) {
        return create_bss_impl<CyphalAsync, Provider, Allocator, Args...>(
            buffer, node, handler, capacity, config, std::forward<Args>(args)...);
    }

    ~CyphalAsync() override {
        std::unique_lock lock(context->mutex);
        context->stopped = true;
        for (auto& entry : context->sessions) {
            auto& session = entry.second;
            for (auto& op : session.queue) op->status = RequestStatus::Cancelled;
            session.active.reset();
        }
        context->changed.notify_all();
        lock.unlock();
#ifdef __linux__
        stop_all_threads();
#endif
        // Detach captures outside the lock, including callbacks that own their own future.
        for (auto& entry : context->sessions) {
            for (auto& op : entry.second.queue) op->continuation = {};
            entry.second.queue.clear();
        }
        for (auto& op : context->completed) op->continuation = {};
        context->completed.clear();
    }

    void poll() {
        auto state = context;
        state->dispatch(false);
    }

    void loop() override {
#ifdef __linux__
        using namespace std::chrono;
        int wait_ms = 0;
        if (!has_unsent_frames()) {
            std::lock_guard lock(context->mutex);
            if (context->completed.empty()) {
                const auto until = std::min(context->next_deadline(), Clock::now() + milliseconds(50));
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
    void start_threads(uint64_t tx_delay_micros = 50) override {
        start_threads(tx_delay_micros, AsyncDispatch::Automatic);
    }

    void start_threads(uint64_t tx_delay_micros, AsyncDispatch mode) {
        if (dispatcher.joinable()) throw std::logic_error("Cyphal dispatcher still running");
        CyphalInterface::start_threads(tx_delay_micros);
        if (mode == AsyncDispatch::Manual) return;
        try {
            std::lock_guard lock(context->mutex);
            dispatcher = std::thread([state = context] { state->dispatch(true); });
            context->automatic = true;
        } catch (...) {
            CyphalInterface::stop_all_threads();
            throw;
        }
    }

    void stop_all_threads() override {
        {
            std::lock_guard lock(context->mutex);
            context->automatic = false;
            context->changed.notify_all();
        }
        if (dispatcher.joinable()) {
            // A callback may release the last owner. The worker holds only the context.
            if (dispatcher.get_id() != std::this_thread::get_id()) dispatcher.join();
            else if (context->stopped) dispatcher.detach();
        }
        CyphalInterface::stop_all_threads();
    }
#endif

    template<class Request>
    auto call_service(CanardNodeID node, CanardPortID port, const Request& request, Timeout timeout) {
        using Response = typename CyphalServiceTraits<Request>::Response;
        return submit<Response>(node, port, request, timeout, [](const Response& msg) { return msg; });
    }

    template<class Request>
    auto call_service(CanardNodeID node, const Request& request, Timeout timeout) {
        return call_service(node, CyphalServiceTraits<Request>::port_id, request, timeout);
    }

    template<class T>
    CyphalFuture<T> read_register(CanardNodeID node, std::string_view name, Timeout timeout) {
        return access<T>(node, name, nullptr, timeout);
    }

    template<class T>
    auto write_register(CanardNodeID node, std::string_view name, const T& value, Timeout timeout) {
        if constexpr (std::is_convertible_v<const T&, std::string_view>) {
            std::string text(value);
            return access(node, name, &text, timeout);
        } else {
            return access(node, name, &value, timeout);
        }
    }

private:
    template<class T>
    CyphalFuture<T> access(CanardNodeID node, std::string_view name, const T* value, Timeout timeout) {
        RegisterAccessRequest request{};
        if (name.empty() || name.size() > sizeof(request.name.name.elements) ||
            name.find('\0') != std::string_view::npos) {
            return invalid<T>();
        }
        request.name.name.count = name.size();
        std::memcpy(request.name.name.elements, name.data(), name.size());
        if (value) {
            auto& out = request.value;
            if constexpr (std::is_same_v<T, float>) fill_register_real32(out, *value);
            else if constexpr (std::is_same_v<T, int32_t>) fill_register_integer32(out, *value);
            else if constexpr (std::is_same_v<T, uint32_t>) fill_register_natural32(out, *value);
            else if constexpr (std::is_same_v<T, bool>) fill_register_bit(out, *value);
            else if constexpr (std::is_same_v<T, std::string>) {
                if (value->size() > sizeof(out._string.value.elements)) return invalid<T>();
                fill_register_string(out, *value);
            } else static_assert(CyphalAlwaysFalse<T>::value, "Unsupported register type");
        }
        return submit<T>(node, CyphalServiceTraits<RegisterAccessRequest>::port_id, request, timeout,
            [write = value != nullptr](const RegisterAccessResponse& response) -> std::optional<T> {
                if (write && !response._mutable) return {};
                const auto& v = response.value;
                if constexpr (std::is_same_v<T, float>) {
                    if (v._tag_ == REGISTER_REAL32_TAG && v.real32.value.count == 1) return v.real32.value.elements[0];
                } else if constexpr (std::is_same_v<T, int32_t>) {
                    if (v._tag_ == REGISTER_INTEGER32_TAG && v.integer32.value.count == 1) return v.integer32.value.elements[0];
                } else if constexpr (std::is_same_v<T, uint32_t>) {
                    if (v._tag_ == REGISTER_NATURAL32_TAG && v.natural32.value.count == 1) return v.natural32.value.elements[0];
                } else if constexpr (std::is_same_v<T, bool>) {
                    if (v._tag_ == REGISTER_BIT_TAG && v.bit.value.count == 1) return (v.bit.value.bitpacked[0] & 1U) != 0;
                } else if (v._tag_ == REGISTER_STRING_TAG) {
                    return std::string(reinterpret_cast<const char*>(v._string.value.elements), v._string.value.count);
                }
                return {};
            });
    }

    template<class T>
    CyphalFuture<T> invalid() {
        CyphalFuture<T> result(context);
        result.op->status = RequestStatus::InvalidArgument;
        return result;
    }
};
