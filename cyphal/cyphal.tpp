#pragma once

#include "cyphal/subscriptions/callbacks.h"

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
