/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
/*!
  @file m5_utility_version.hpp
  @brief Version of M5Utility, to test at compile time (as ESP_IDF_VERSION)
  @details Keep the values the same as library.properties / library.json / idf_component.yml.
  M5Utility 0.3.1 and older do not have these macros, so test that they are defined first:
  @code
  #if defined(M5_UTILITY_VERSION)
  #if M5_UTILITY_VERSION >= M5_UTILITY_VERSION_VAL(0, 3, 2)
  // Use what 0.3.2 added
  #endif
  #endif
  @endcode
  (The two `#if` are needed: in one line, an undefined M5_UTILITY_VERSION_VAL() is an error even after a false
  defined() test.)
*/
#ifndef M5_UTILITY_VERSION_HPP
#define M5_UTILITY_VERSION_HPP

#define M5_UTILITY_VERSION_MAJOR 0  //!< Major version
#define M5_UTILITY_VERSION_MINOR 3  //!< Minor version
#define M5_UTILITY_VERSION_PATCH 3  //!< Patch version

//! @brief Make a version value comparable with M5_UTILITY_VERSION
#define M5_UTILITY_VERSION_VAL(major, minor, patch) (((major) << 16) | ((minor) << 8) | (patch))

//! @brief Current version as a comparable value
#define M5_UTILITY_VERSION \
    M5_UTILITY_VERSION_VAL(M5_UTILITY_VERSION_MAJOR, M5_UTILITY_VERSION_MINOR, M5_UTILITY_VERSION_PATCH)

#endif
