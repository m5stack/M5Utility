/*
 * SPDX-FileCopyrightText: 2024 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
/*!
  @file compatibility_feature.hpp
  @brief Maintain compatibility with Arduino API, etc.
*/
#ifndef M5_UTILITY_COMPATIBILITY_FEATURE_HPP
#define M5_UTILITY_COMPATIBILITY_FEATURE_HPP

#include <cstdint>
#include <type_traits>

#include "platform_detect.hpp"

namespace m5 {
namespace utility {

///@name Arduino API
///@{
/*!
  @brief Returns the number of milliseconds passed since the Arduino board began running the current program
 */
unsigned long millis();

/*!
  @brief Returns the number of microseconds since the Arduino board began running the current program
*/
unsigned long micros();

/*!
  @brief Pauses the program for the amount of time (in milliseconds) specified as parameter
  @param ms delay time (ms)
  @warning Accuracy varies depending on the environment.
  @note With M5UTILITY_TIME_SOURCE_ESP the delay is rounded up to whole FreeRTOS
  ticks, so a nonzero delay shorter than one tick still blocks until a tick
  boundary instead of returning at once. The resolution is therefore one tick:
  at the ESP-IDF default CONFIG_FREERTOS_HZ=100 (10 ms per tick), delay(15)
  sleeps 10 to 20 ms depending on where in the tick it is called. Set
  CONFIG_FREERTOS_HZ=1000 for 1 ms resolution (Arduino-ESP32 already uses 1000 Hz)
*/
void delay(const unsigned long ms);

/*!
  @brief Pauses the program for the amount of time (in microseconds) specified by the parameter
  @param us delay time (us)
  @warning Accuracy varies depending on the environment.
*/
void delayMicroseconds(const unsigned int us);
///@}

#if (M5UTILITY_TIME_SOURCE == M5UTILITY_TIME_SOURCE_ESP) || (M5UTILITY_TIME_SOURCE == M5UTILITY_TIME_SOURCE_CHRONO)
///@name 64-bit clock
///@{
/*!
  @brief Returns the number of milliseconds passed since the program began running, as a 64-bit value
  @note Unlike millis(), whose 32-bit unsigned long wraps in about 49.7 days on
  ESP32, this does not wrap in any practical uptime
  @note Available only with M5UTILITY_TIME_SOURCE_ESP and
  M5UTILITY_TIME_SOURCE_CHRONO. Not declared with M5UTILITY_TIME_SOURCE_ARDUINO,
  whose underlying ::millis() is 32-bit and cannot be widened without tracking
  its wrap
 */
uint64_t millis64();

/*!
  @brief Returns the number of microseconds passed since the program began running, as a 64-bit value
  @note Available only where millis64() is; see millis64()
 */
uint64_t micros64();
///@}
#endif

///@name Elapsed time
///@{
/*!
  @brief Elapsed time unit (ms)
  @note Identical to the return type of millis(), so the elapsed time is computed
  at the width at which millis() itself wraps. Code driven by a clock of a
  different width should keep that width instead (see elapsedSince(const T, const T))
 */
using elapsed_time_t = unsigned long;

/*!
  @brief Gets the elapsed time between start_at and now
  @param start_at Earlier time
  @param now Current time
  @return Elapsed time (ms)
  @note Unsigned subtraction yields the correct elapsed time even across the wrap
  of the clock
  @note Overload for code that takes its current time from somewhere other than
  millis(), such as an injected clock that unit tests can drive
  @warning The subtraction happens in the caller's own type T, because modular
  arithmetic is only correct when its width matches the width at which the clock
  wraps. Widening a 32-bit clock to a 64-bit type before subtracting breaks the
  wrap, so T is deduced rather than fixed to elapsed_time_t
 */
template <typename T>
inline T elapsedSince(const T start_at, const T now)
{
    return now - start_at;
}

/*!
  @brief Gets the elapsed time since start_at
  @param start_at Time obtained by millis()
  @return Elapsed time (ms)
 */
inline elapsed_time_t elapsedSince(const elapsed_time_t start_at)
{
    return elapsedSince(start_at, millis());
}

/*!
  @brief Has the duration passed between start_at and now?
  @param start_at Earlier time
  @param duration Duration to wait for (ms)
  @param now Current time
  @return True if the duration has passed
  @note Compares the elapsed time rather than a precomputed deadline. A deadline
  such as (start_at + duration) overflows near the wrap of the clock and cuts the
  wait short, so compare the elapsed time instead
  @note Overload for code that takes its current time from somewhere other than
  millis(), such as an injected clock that unit tests can drive. The current time
  is the trailing argument so that the shorter form is a prefix of this one and
  cannot be called by mistake
  @warning The elapsed time is computed in the caller's own type T; see
  elapsedSince(const T, const T). duration is not deduced, so an integer literal
  may be passed without making the deduction ambiguous
 */
template <typename T>
inline bool hasElapsed(const T start_at, const typename std::common_type<T>::type duration, const T now)
{
    return elapsedSince(start_at, now) >= duration;
}

/*!
  @brief Has the duration passed since start_at?
  @param start_at Time obtained by millis()
  @param duration Duration to wait for (ms)
  @return True if the duration has passed
 */
inline bool hasElapsed(const elapsed_time_t start_at, const elapsed_time_t duration)
{
    return hasElapsed(start_at, duration, millis());
}

#if (M5UTILITY_TIME_SOURCE == M5UTILITY_TIME_SOURCE_ESP) || (M5UTILITY_TIME_SOURCE == M5UTILITY_TIME_SOURCE_CHRONO)
/*!
  @brief Elapsed time unit of millis64() (ms)
 */
using elapsed_time64_t = uint64_t;

/*!
  @brief Gets the elapsed time since start_at, on the 64-bit clock
  @param start_at Time obtained by millis64()
  @return Elapsed time (ms)
  @note Named apart from elapsedSince(const elapsed_time_t) because
  elapsed_time_t and elapsed_time64_t are the same type on 64-bit hosts
 */
inline elapsed_time64_t elapsedSince64(const elapsed_time64_t start_at)
{
    return elapsedSince(start_at, millis64());
}

/*!
  @brief Has the duration passed since start_at, on the 64-bit clock?
  @param start_at Time obtained by millis64()
  @param duration Duration to wait for (ms)
  @return True if the duration has passed
  @note Named apart from hasElapsed(const elapsed_time_t, const elapsed_time_t);
  see elapsedSince64()
 */
inline bool hasElapsed64(const elapsed_time64_t start_at, const elapsed_time64_t duration)
{
    return hasElapsed(start_at, duration, millis64());
}
#endif
///@}

}  // namespace utility
}  // namespace m5
#endif
