/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */
/*
  Connection tests of the network helpers on hardware
*/
#include <gtest/gtest.h>
#include <M5Unified.h>
#include <m5_utility/net/net.hpp>
#include <m5_utility/net/ntp.hpp>

using m5::utility::net::Mode;

TEST(Net, ModeIsNoneBeforeBegin)
{
    EXPECT_EQ(m5::utility::net::mode(), Mode::None);
}
