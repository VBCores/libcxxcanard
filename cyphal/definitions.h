#pragma once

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
