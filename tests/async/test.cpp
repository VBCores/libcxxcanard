#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cyphal/async_api.hpp>
#include <cyphal/providers/FDCAN_generic.h>
#include <uavcan/node/GetInfo_1_0.hpp>
#include <cyphal/allocators/sys/sys_allocator.h>
#include <voltbro/echo/echo_service_1_0.hpp>

using namespace std::chrono_literals;
using Echo = voltbro_echo_echo_service_Request_1_0;
using Pong = voltbro_echo_echo_service_Response_1_0;
static_assert(std::is_same_v<CyphalServiceTraits<Echo>::Response, Pong>);
static_assert(CyphalServiceTraits<RegisterAccessRequest>::port_id == 384);

static const UtilityConfig config([] {
    return std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}, [] { std::abort(); });

// Deliver CAN FD frames between two real libcanard instances, one direction at a time.
struct Wire : AbstractCANProvider {
    using Handler = Wire*;
    template<class Allocator>
    static Wire* create_heap(Handler peer, CanardNodeID node, size_t capacity, const UtilityConfig&) {
        auto* wire = new Wire(node, capacity);
        wire->peer = peer;
        return wire;
    }
    template<class Allocator>
    static Wire* create_bss(std::byte** buffer, Handler peer, CanardNodeID node, size_t capacity, const UtilityConfig&) {
        auto* wire = new (*buffer) Wire(node, capacity);
        *buffer += sizeof(Wire);
        wire->peer = peer;
        return wire;
    }
    std::mutex mutex;
    Wire* peer = nullptr;
    explicit Wire(CanardNodeID node, size_t capacity = 64)
        : AbstractCANProvider(64, 64, capacity, config) {
        setup(new SystemAllocator(0, config), node, delete_allocator);
    }
    void lock_canard() override { mutex.lock(); }
    void unlock_canard() override { mutex.unlock(); }
    int write_frame(const CanardTxQueueItem* frame) override {
        peer->accept_rx_frame(frame->frame);
        return 1;
    }
    void process_canard_rx(bool) override {}
    void can_loop(bool no_tx) override {
        if (!no_tx) process_canard_tx();
        else std::this_thread::sleep_for(100us);
    }
    bool read_frame(CanardFrame*, void*) override { return false; }
    uint32_t len_to_dlc(size_t) override { return 0; }
    size_t dlc_to_len(uint32_t) override { return 0; }
};

#if defined(__cpp_lib_coroutine)
struct Task {
    struct promise_type {
        Task get_return_object() { return {std::coroutine_handle<promise_type>::from_promise(*this)}; }
        std::suspend_never initial_suspend() noexcept { return {}; }
        std::suspend_always final_suspend() noexcept { return {}; }
        void return_void() {}
        void unhandled_exception() { std::abort(); }
    };
    std::coroutine_handle<promise_type> handle;
    ~Task() { handle.destroy(); }
};

Task await_echo(CyphalAsync& async, bool& resumed) {
    auto result = co_await async.call_service(9, 248, Echo{}, 1s);
    assert(result);
    resumed = true;
}

#ifdef __linux__
Task await_timeout(CyphalAsync& api, std::promise<std::thread::id>& done) {
    auto f = api.call_service(10, 250, Echo{}, 10ms);
    auto result = co_await f;
    assert(!result && f.status() == RequestStatus::Timeout);
    done.set_value(std::this_thread::get_id());
}
#endif
#endif

int main() {
    for (uint32_t dlc = 0; dlc < std::size(CanardCANDLCToLength); ++dlc) {
        assert(fdcan_dlc_to_len(dlc) == CanardCANDLCToLength[dlc]);
    }
    assert(fdcan_dlc_to_len(16) == CANARD_MTU_CAN_FD);

    auto* a = new Wire(33);
    auto* b = new Wire(9);
    a->peer = b;
    b->peer = a;
    auto client = std::make_shared<CyphalAsync>(33, config, a);
    auto server = std::make_shared<CyphalInterface>(9, config, b);
    auto exchange = [&] { client->process_canard_tx(); server->process_canard_tx(); };
    // GetInfo has a zero-byte request. It must still be sent and answered.
    using GetInfo = uavcan_node_GetInfo_Request_1_0;
    server->subscribe<GetInfo>(CyphalServiceTraits<GetInfo>::port_id, CanardTransferKindRequest,
        [&](const GetInfo&, CanardRxTransfer* rx) {
            uavcan_node_GetInfo_Response_1_0 info{};
            info.protocol_version.major = 1;
            server->send_response(&info, rx);
        });
    auto info = client->call_service(9, GetInfo{}, 1s);
    exchange();
    assert(info.ready());
    const auto response = info.get();
    assert(response && response->protocol_version.major == 1);

    std::vector<unsigned> ids;
    server->subscribe<Echo>(248, CanardTransferKindRequest, [&](const Echo& msg, CanardRxTransfer* rx) {
        ids.push_back(rx->metadata.transfer_id);
        Pong pong{};
        pong.pong = msg.ping;
        server->send_response(&pong, rx);
    });
    RegisterAccessResponse reg{};
    server->subscribe<RegisterAccessRequest>(384, CanardTransferKindRequest,
        [&](const RegisterAccessRequest& msg, CanardRxTransfer* rx) {
            assert(msg.name.name.count == 1 && msg.name.name.elements[0] == 'x');
            if (msg.value._tag_ != REGISTER_EMPTY_TAG && reg._mutable) reg.value = msg.value;
            server->send_response(&reg, rx);
        });

    auto& async = *client;
    bool timeout_seen = false;
    async.call_service(9, 241, Echo{}, 1ms).then([&](auto result, RequestStatus status) {
        assert(!result && status == RequestStatus::Timeout);
        timeout_seen = true;
    });
    std::this_thread::sleep_for(3ms);
    static_cast<CyphalInterface&>(async).loop();
    assert(timeout_seen);
    client->clear_queue();
    client->subscribe<Pong>(242, CanardTransferKindResponse, [](const Pong&, CanardRxTransfer*) {});
    assert(async.call_service(9, 242, Echo{}, 1s).status() == RequestStatus::Busy);
    assert(async.call_service(9, 243, Echo{}, 0us).status() == RequestStatus::Timeout);
    assert(async.call_service(9, 512, Echo{}, 1s).status() == RequestStatus::InvalidArgument);
    assert(async.call_service(128, 243, Echo{}, 1s).status() == RequestStatus::InvalidArgument);
    Echo req{};
    req.ping.value.count = 150;
    req.ping.value.elements[149] = 42;
    for (unsigned i = 0; i < 100; ++i) {
        auto f = async.call_service(9, 248, req, 1s);
        assert(!f.ready());
        exchange();
        assert(f.status() == RequestStatus::Success && f.get()->pong.value.elements[149] == 42);
        assert(ids.back() == i % 32);
    }
    // A reply with the same transfer ID and port from another node must not complete our request.
    auto missing = async.call_service(10, 248, Echo{}, 1s);
    CanardRxTransfer unsolicited{};
    unsolicited.metadata.remote_node_id = 33;
    unsolicited.metadata.port_id = 248;
    unsolicited.metadata.transfer_id = 0;
    Pong unrelated{};
    server->send_response(&unrelated, &unsolicited);
    server->process_canard_tx();
    assert(!missing.ready() && missing.cancel());
    client->clear_queue();

    auto delayed = async.call_service(9, 248, Echo{}, 20ms);
    client->process_canard_tx(); // Hold the answer on the server until after timeout.
    unsigned callbacks = 0;
    delayed.then([&](auto value, RequestStatus status) {
        assert(!value && status == RequestStatus::Timeout);
        ++callbacks;
    });
    auto next = async.call_service(9, 248, req, 1s);
    assert(!client->has_unsent_frames());
    assert(delayed.wait_for(1ms) == std::future_status::timeout);
    assert(!delayed.get() && delayed.status() == RequestStatus::Timeout);
    server->process_canard_tx();
    assert(!next.ready());
    exchange();
    assert(next.get()->pong.value.count == 150);
    for (int i = 0; i < 30; ++i) {
        auto f = async.call_service(9, 248, Echo{}, 1s);
        exchange();
        assert(f.get());
    }
    auto round_trip = [&] {
        auto f = async.call_service(9, 248, req, 300ms);
        exchange();
        auto r = f.get();
        assert(r && r->pong.value.count == 150);
    };
    round_trip(); // Previously Busy despite the late response having arrived.
    async.poll();
    assert(callbacks == 1 && delayed.status() == RequestStatus::Timeout);

    // RX can observe the deadline before the poller. Do not quarantine a received reply.
    auto expired = async.call_service(9, 248, Echo{}, 10ms);
    client->process_canard_tx();
    std::this_thread::sleep_for(15ms);
    server->process_canard_tx();
    assert(expired.status() == RequestStatus::Timeout);
    for (int i = 0; i < 32; ++i) round_trip();

    // Expiration must also reclaim idle entries without a subsequent call.
    cyphal_async_detail::Context state;
    auto& idle = state.sessions[{101, 9}];
    idle.quarantine[1] = std::chrono::steady_clock::now();
    idle.quarantine[2] = std::chrono::steady_clock::now() + 1s;
    state.dispatch(false);
    assert(idle.quarantine.size() == 1 && idle.quarantine.count(2));
    assert(state.next_deadline() == idle.quarantine.at(2));

    // A genuinely lost response blocks reuse, then expires even when the FIFO is idle.
    auto lost = async.call_service(9, 248, Echo{}, 10ms);
    client->process_canard_tx();
    server->clear_queue();
    assert(!lost.get());
    const auto lost_id = ids.back();
    for (int i = 0; i < 31; ++i) round_trip();
    assert(async.call_service(9, 248, Echo{}, 1s).status() == RequestStatus::Busy);
    assert(!client->has_unsent_frames());
    std::this_thread::sleep_for(std::chrono::microseconds(CANARD_DEFAULT_TRANSFER_ID_TIMEOUT_USEC) + 10ms);
    async.poll();
    round_trip();
    assert(ids.back() == lost_id);

    // The delayed frame may be the last one received just before ID reuse.
    auto cancelled = async.call_service(9, 248, Echo{}, 1s);
    client->process_canard_tx();
    server->clear_queue();
    unsolicited.metadata.transfer_id = ids.back();
    assert(cancelled.cancel());
    for (int i = 0; i < 31; ++i) round_trip();
    assert(async.call_service(9, 248, Echo{}, 1s).status() == RequestStatus::Busy);
    server->send_response(&unrelated, &unsolicited);
    server->process_canard_tx();
    round_trip();
    assert(cancelled.status() == RequestStatus::Cancelled);

    reg._mutable = true;
    auto verify = [&](auto value) {
        auto written = async.write_register(9, "x", value, 1s);
        auto read = async.read_register<decltype(value)>(9, "x", 1s);
        exchange();
        assert(written.get() == value && !read.ready());
        exchange();
        assert(read.get() == value);
    };
    fill_register_bit(reg.value, true);
    reg.value.bit.value.count = 2;
    reg.value.bit.value.bitpacked[0] = 3;
    bool first = false;
    assert(parse_register_bit(reg.value, first) && first);
    auto array = async.read_register<bool>(9, "x", 1s);
    exchange();
    assert(array.status() == RequestStatus::InvalidResponse);

    verify(false);
    verify(1.25f);
    verify(int32_t(-50));
    verify(uint32_t(300));
    verify(std::string(256, 's'));
    auto empty = async.write_register(9, "x", "", 1s);
    exchange();
    assert(empty.get() == "");
    auto wrong = async.read_register<float>(9, "x", 1s);
    exchange();
    assert(wrong.status() == RequestStatus::InvalidResponse);
    reg._mutable = false;
    auto ro = async.write_register(9, "x", "text", 1s);
    exchange();
    assert(ro.status() == RequestStatus::InvalidResponse);
    assert(async.write_register(9, "x", std::string(257, 'x'), 1s).status() == RequestStatus::InvalidArgument);
    assert(async.read_register<float>(9, std::string(256, 'x'), 1s).status() == RequestStatus::InvalidArgument);
    assert(async.call_service(9, 384, Echo{}, 1s).status() == RequestStatus::InvalidArgument);

    RegisterAccessRequest access{};
    access.name.name.count = 1;
    access.name.name.elements[0] = 'x';
    auto waiting = async.call_service(10, access, 1s);
    auto other = async.call_service(9, access, 1s);
    bool called = false;
    other.then([&](auto result) {
        assert(result && !result->_mutable && !waiting.ready());
        called = true;
        assert(waiting.cancel());
    });
    exchange();
    assert(other.ready() && !called);
    async.poll();
    assert(called && waiting.status() == RequestStatus::Cancelled);

    // Check bounded FIFO, cancellation and expiration of an unsent request.
    auto head = async.call_service(10, 249, Echo{}, 1s);
    auto short_lived = async.call_service(10, 249, Echo{}, 1ms);
    assert(!short_lived.get() && !head.ready());
    for (int i = 0; i < 31; ++i) async.call_service(10, 249, Echo{}, 1s);
    assert(async.call_service(10, 249, Echo{}, 1s).status() == RequestStatus::Busy);
    client->clear_queue();

    // A transport thread can wake a blocking reader without running callbacks.
    auto threaded = async.call_service(9, access, 1s);
    std::thread transport(exchange);
    assert(threaded.get());
    transport.join();

    auto* wire = new Wire(34, 1);
    auto small = std::make_shared<CyphalAsync>(34, config, wire);
    CanardTransferID tid = 31;
    assert(!small->try_send_request(&req, 248, &tid, 9) && tid == 31);
    assert(small->queue_size() == 0);
    Echo tiny{};
    assert(small->try_send_request(&tiny, 248, &tid, 9) && tid == 0);
    assert(!small->try_send_request(&tiny, 248, &tid, 9) && tid == 0);
#ifdef __linux__
    small->send_request(&tiny, 248, &tid, 9); // Legacy OOM path must release the provider lock.
    assert(small->queue_size() == 1);
#endif
    small->clear_queue();
    auto orphan = [&] {
        auto& temp = *small;
        assert(temp.call_service(9, 248, req, 1s).status() == RequestStatus::TransportError);
        auto f = temp.call_service(9, 248, tiny, 1s);
        f.then([f](auto) { std::abort(); });
        return f;
    }();
    // Destroy before TX drains. LeakSanitizer checks the unsent frame.
    assert(small->queue_size() == 1);
    small.reset();
    assert(orphan.status() == RequestStatus::Cancelled);

#if defined(__cpp_lib_coroutine)
    auto* c = new Wire(35);
    c->peer = b;
    b->peer = c;
    auto bus = std::make_shared<CyphalAsync>(35, config, c);
    auto& coro = *bus;
    bool resumed = false;
    auto task = await_echo(coro, resumed);
    bus->process_canard_tx();
    server->process_canard_tx();
    assert(!resumed);
    coro.poll();
    assert(resumed && task.handle.done());
    resumed = false;
    { auto abandoned = await_echo(coro, resumed); }
    bus->process_canard_tx();
    server->process_canard_tx();
    coro.poll();
    assert(!resumed);
#endif

    alignas(Wire) alignas(CyphalAsync) std::byte buffer[sizeof(Wire) + sizeof(CyphalAsync)];
    auto* placed = CyphalAsync::create_bss<Wire, SystemAllocator>(buffer, 36, b, 64, config);
    static_assert(std::is_same_v<decltype(placed), CyphalAsync*>);
    auto timed = placed->call_service(9, 248, Echo{}, 1ms);
    std::this_thread::sleep_for(3ms);
    placed->loop();
    assert(timed.status() == RequestStatus::Timeout);
    placed->~CyphalAsync();

    auto api = CyphalAsync::create_heap<Wire, SystemAllocator>(37, b, 64, config);
    static_assert(std::is_same_v<decltype(api), std::shared_ptr<CyphalAsync>>);
    std::shared_ptr<CyphalInterface> base = api;
    assert(api->shared_from_this() == base);
#ifdef __linux__
    const auto caller = std::this_thread::get_id();
    for (int pass = 0; pass < 3; ++pass) {
        base->start_threads();
        std::promise<std::thread::id> dispatched;
        auto done = dispatched.get_future();
        auto long_call = api->call_service(10, 250, Echo{}, 5s);
        api->call_service(10, 250, Echo{}, 10ms).then([&](auto value, RequestStatus status) {
            assert(!value && status == RequestStatus::Timeout);
            dispatched.set_value(std::this_thread::get_id());
        });
        assert(done.wait_for(1s) == std::future_status::ready);
        const auto dispatch_id = done.get();
        assert(dispatch_id != caller);
#if defined(__cpp_lib_coroutine)
        std::promise<std::thread::id> resumed_on;
        auto event = resumed_on.get_future();
        auto timeout_task = await_timeout(*api, resumed_on);
        assert(event.wait_for(1s) == std::future_status::ready && event.get() == dispatch_id);
#endif
        assert(long_call.cancel());
        std::promise<void> late;
        long_call.then([&](auto) { late.set_value(); });
        assert(late.get_future().wait_for(1s) == std::future_status::ready);
        base->stop_all_threads();

        api->start_threads(50, AsyncDispatch::Manual);
        bool ran = false;
        auto manual = api->call_service(10, 250, Echo{}, 5ms);
        manual.then([&](auto) {
            assert(std::this_thread::get_id() == caller);
            ran = true;
        });
        assert(!manual.get() && !ran);
        api->poll();
        assert(ran);
        api->stop_all_threads();
    }
    api->start_threads();
    auto pending = api->call_service(10, 251, Echo{}, 1h);
    base.reset();
    api.reset();
    assert(pending.status() == RequestStatus::Cancelled);
#endif

}
