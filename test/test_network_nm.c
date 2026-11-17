//-------------------------------------------------------------------------------------------------
// Copyright (c) 2026 Marcus Geelnard
//
// Permission is hereby granted, free of charge, to any person obtaining a copy of this software and
// associated documentation files (the "Software"), to deal in the Software without restriction,
// including without limitation the rights to use, copy, modify, merge, publish, distribute,
// sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all copies or
// substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT
// NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
// NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
// DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
//-------------------------------------------------------------------------------------------------

#include <minitest.h>
#include <stdbool.h>

#include "network_internal.h"

#define NM "/org/freedesktop/NetworkManager"
#define NM_IFACE "org.freedesktop.NetworkManager"
#define AP NM "/AccessPoint/7"

TEST_MAIN("network_nm") {
  TEST_CASE("changes of the NetworkManager object are status changes") {
    CHECK_EQ_BOOL(network_nm_is_status_change(NM, NM_IFACE, ""), true);
    CHECK_EQ_BOOL(network_nm_is_status_change(NM, NM_IFACE ".Other", ""), false);
  }

  TEST_CASE("changes of the devices are status changes") {
    CHECK_EQ_BOOL(network_nm_is_status_change(NM "/Devices/2", NM_IFACE ".Device", ""), true);
    CHECK_EQ_BOOL(network_nm_is_status_change(NM "/Devices/2", NM_IFACE ".Device.Wired", ""), true);
    CHECK_EQ_BOOL(network_nm_is_status_change(NM "/Devices/3", NM_IFACE ".Device.Wireless", ""),
                  true);
  }

  TEST_CASE("the traffic statistics of the devices are ignored") {
    CHECK_EQ_BOOL(network_nm_is_status_change(NM "/Devices/2", NM_IFACE ".Device.Statistics", ""),
                  false);
  }

  TEST_CASE("only the active access point is a status change") {
    CHECK_EQ_BOOL(network_nm_is_status_change(AP, NM_IFACE ".AccessPoint", AP), true);
    CHECK_EQ_BOOL(network_nm_is_status_change(AP, NM_IFACE ".AccessPoint", NM "/AccessPoint/8"),
                  false);
    CHECK_EQ_BOOL(network_nm_is_status_change(AP, NM_IFACE ".AccessPoint", ""), false);
    CHECK_EQ_BOOL(network_nm_is_status_change(AP, NM_IFACE ".AccessPoint", NULL), false);
  }

  TEST_CASE("other objects are ignored") {
    CHECK_EQ_BOOL(
        network_nm_is_status_change(NM "/ActiveConnection/1", NM_IFACE ".Connection.Active", ""),
        false);
    CHECK_EQ_BOOL(
        network_nm_is_status_change(NM "/Settings/4", NM_IFACE ".Settings.Connection", ""), false);
    CHECK_EQ_BOOL(network_nm_is_status_change(NM "/DevicesX", NM_IFACE ".Device", ""), false);
  }

  TEST_CASE("missing arguments are ignored") {
    CHECK_EQ_BOOL(network_nm_is_status_change(NULL, NM_IFACE, ""), false);
    CHECK_EQ_BOOL(network_nm_is_status_change(NM, NULL, ""), false);
  }
}
