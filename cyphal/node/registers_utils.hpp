#pragma once

#include <cyphal/node/registers_handler.hpp>

static constexpr uint8_t REGISTER_EMPTY_TAG = 0U;
static constexpr uint8_t REGISTER_INTEGER32_TAG = 5U;
static constexpr uint8_t REGISTER_STRING_TAG = 1U;
static constexpr uint8_t REGISTER_BIT_TAG = 3U;
static constexpr uint8_t REGISTER_REAL32_TAG = 13U;
static constexpr uint8_t REGISTER_NATURAL32_TAG = 9U;

/// Read the first Bit element. Return false and leave the output unchanged for a different type or empty array.
inline bool parse_register_bit(const uavcan_register_Value_1_0& value, bool& parsed) {
    if (value._tag_ != REGISTER_BIT_TAG || value.bit.value.count == 0) {
        return false;
    }
    parsed = value.bit.value.bitpacked[0] == 1;
    return true;
}

/// Read the first Real32 element. Return false and leave the output unchanged for a different type or empty array.
inline bool parse_register_real32(const uavcan_register_Value_1_0& value, float& parsed) {
    if (value._tag_ != REGISTER_REAL32_TAG || value.real32.value.count == 0) {
        return false;
    }
    parsed = value.real32.value.elements[0];
    return true;
}

/// Read the first Integer32 element. Return false and leave the output unchanged for a different type or empty array.
inline bool parse_register_integer32(const uavcan_register_Value_1_0& value, int32_t& parsed) {
    if (value._tag_ != REGISTER_INTEGER32_TAG || value.integer32.value.count == 0) {
        return false;
    }
    parsed = value.integer32.value.elements[0];
    return true;
}

/// Read the first Natural32 element. Return false and leave the output unchanged for a different type or empty array.
inline bool parse_register_natural32(const uavcan_register_Value_1_0& value, uint32_t& parsed) {
    if (value._tag_ != REGISTER_NATURAL32_TAG || value.natural32.value.count == 0) {
        return false;
    }
    parsed = value.natural32.value.elements[0];
    return true;
}

/// Set the returned register value to a single Bit element.
inline void fill_register_bit(uavcan_register_Value_1_0& out, bool value) {
    out._tag_ = REGISTER_BIT_TAG;
    out.bit.value.bitpacked[0] = value;
    out.bit.value.count = 1;
}

/// Set the returned register value to a single Real32 element.
inline void fill_register_real32(uavcan_register_Value_1_0& out, float value) {
    out._tag_ = REGISTER_REAL32_TAG;
    out.real32.value.elements[0] = value;
    out.real32.value.count = 1;
}

/// Set the returned register value to a single Integer32 element.
inline void fill_register_integer32(uavcan_register_Value_1_0& out, int32_t value) {
    out._tag_ = REGISTER_INTEGER32_TAG;
    out.integer32.value.elements[0] = value;
    out.integer32.value.count = 1;
}

/// Set the returned register value to a single Natural32 element.
inline void fill_register_natural32(uavcan_register_Value_1_0& out, uint32_t value) {
    out._tag_ = REGISTER_NATURAL32_TAG;
    out.natural32.value.elements[0] = value;
    out.natural32.value.count = 1;
}

/// Copy a byte string to the output register. The caller must limit the value to 256 bytes.
inline void fill_register_string(uavcan_register_Value_1_0& out, std::string_view value) {
    out._tag_ = REGISTER_STRING_TAG;
    memcpy(out._string.value.elements, value.data(), value.size());
    out._string.value.count = value.size();
}
