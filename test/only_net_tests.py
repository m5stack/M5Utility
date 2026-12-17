# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
#
# SPDX-License-Identifier: MIT
"""PlatformIO extra script: builds only the tests of the network helpers.

GoogleTest registers every test on the heap before the scheduler starts. On ESP32 there is no room for all of them
together with the tests of test/embedded/test_net, so the others run on their own (e.g. test_Core).
"""
import os

Import("env")  # noqa: F821


def only_net(node):
    name = os.path.basename(node.srcnode().get_path())
    return node if not name.endswith("_test.cpp") or name.startswith("net_") else None


env.AddBuildMiddleware(only_net)  # noqa: F821
