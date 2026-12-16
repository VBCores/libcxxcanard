#pragma once

#include <cstring>
#include <cyphal/node/registers_handler.hpp>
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
