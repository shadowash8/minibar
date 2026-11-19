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
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <dbus/dbus.h>

#include <system/dbus_source.h>

#include "network_internal.h"

#define NM "/org/freedesktop/NetworkManager"
#define NM_IFACE "org.freedesktop.NetworkManager"
#define AP NM "/AccessPoint/7"

static void append_variant(DBusMessageIter* dict,
                           const char* key,
                           const char* signature,
                           const void* value) {
  DBusMessageIter entry;
  dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
  dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
  DBusMessageIter var;
  dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, signature, &var);
  dbus_message_iter_append_basic(&var, signature[0], value);
  dbus_message_iter_close_container(&entry, &var);
  dbus_message_iter_close_container(dict, &entry);
}

static void append_bytes(DBusMessageIter* dict, const char* key, const char* bytes, int length) {
  DBusMessageIter entry;
  dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
  dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
  DBusMessageIter var;
  dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "ay", &var);
  DBusMessageIter array;
  dbus_message_iter_open_container(&var, DBUS_TYPE_ARRAY, "y", &array);
  for (int i = 0; i < length; ++i) {
    unsigned char byte = (unsigned char)bytes[i];
    dbus_message_iter_append_basic(&array, DBUS_TYPE_BYTE, &byte);
  }
  dbus_message_iter_close_container(&var, &array);
  dbus_message_iter_close_container(&entry, &var);
  dbus_message_iter_close_container(dict, &entry);
}

static DBusMessage* create_properties(void) {
  DBusMessage* msg = dbus_message_new_signal("/org/test/Object", "org.test.Interface", "Test");
  DBusMessageIter args;
  dbus_message_iter_init_append(msg, &args);
  DBusMessageIter dict;
  dbus_message_iter_open_container(&args, DBUS_TYPE_ARRAY, "{sv}", &dict);

  uint32_t number = 4711;
  append_variant(&dict, "Number", "u", &number);
  bool flag = true;
  dbus_bool_t dbus_flag = flag ? TRUE : FALSE;
  append_variant(&dict, "Flag", "b", &dbus_flag);
  const char* text = "hello";
  append_variant(&dict, "Text", "s", &text);
  const char* path = "/org/test/Path";
  append_variant(&dict, "Path", "o", &path);
  append_bytes(&dict, "Bytes", "abc", 3);

  dbus_message_iter_close_container(&args, &dict);
  return msg;
}

static bool properties_changed(network_t* self,
                               const char* path,
                               const char* iface,
                               const char* key) {
  DBusMessage* msg = dbus_message_new_signal(path, "org.test.Interface", "PropertiesChanged");
  DBusMessageIter args;
  dbus_message_iter_init_append(msg, &args);
  dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, &iface);
  DBusMessageIter dict;
  dbus_message_iter_open_container(&args, DBUS_TYPE_ARRAY, "{sv}", &dict);
  if (key != NULL) {
    uint32_t value = 1;
    append_variant(&dict, key, "u", &value);
  }
  dbus_message_iter_close_container(&args, &dict);

  const bool result = network_nm_properties_changed(self, msg);
  dbus_message_unref(msg);
  return result;
}

TEST_MAIN("network_nm") {
  TEST_CASE("shared D-Bus property helpers parse GetAll replies") {
    DBusMessage* msg = create_properties();
    DBusMessageIter args;
    CHECK_EQ_BOOL(dbus_message_iter_init(msg, &args), true);

    DBusMessageIter value;
    uint32_t number = 0;
    CHECK_EQ_BOOL(dbus_source_property_value(&args, "Number", &value), true);
    CHECK_EQ_BOOL(dbus_source_variant_get_uint32(&value, &number), true);
    CHECK_EQ_UINT(number, 4711);

    bool flag = false;
    CHECK_EQ_BOOL(dbus_source_property_value(&args, "Flag", &value), true);
    CHECK_EQ_BOOL(dbus_source_variant_get_bool(&value, &flag), true);
    CHECK_EQ_BOOL(flag, true);

    const char* text = NULL;
    CHECK_EQ_BOOL(dbus_source_property_value(&args, "Text", &value), true);
    CHECK_EQ_BOOL(dbus_source_variant_get_string(&value, &text), true);
    CHECK_EQ_STR(text, "hello");

    const char* path = NULL;
    CHECK_EQ_BOOL(dbus_source_property_value(&args, "Path", &value), true);
    CHECK_EQ_BOOL(dbus_source_variant_get_object_path(&value, &path), true);
    CHECK_EQ_STR(path, "/org/test/Path");

    char bytes[8] = {0};
    CHECK_EQ_BOOL(dbus_source_property_value(&args, "Bytes", &value), true);
    CHECK_EQ_BOOL(dbus_source_variant_get_bytes(&value, bytes, sizeof(bytes)), true);
    CHECK_EQ_STR(bytes, "abc");

    CHECK_EQ_BOOL(dbus_source_property_value(&args, "Missing", &value), false);
    dbus_message_unref(msg);
  }

  TEST_CASE("shared D-Bus dictionary helper handles nested settings") {
    DBusMessage* msg = dbus_message_new_signal("/org/test/Object", "org.test.Interface", "Test");
    DBusMessageIter args;
    dbus_message_iter_init_append(msg, &args);
    DBusMessageIter settings;
    dbus_message_iter_open_container(&args, DBUS_TYPE_ARRAY, "{sa{sv}}", &settings);

    DBusMessageIter entry;
    dbus_message_iter_open_container(&settings, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
    const char* key = "802-11-wireless";
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
    DBusMessageIter props;
    dbus_message_iter_open_container(&entry, DBUS_TYPE_ARRAY, "{sv}", &props);
    append_bytes(&props, "ssid", "my-wifi", 7);
    dbus_message_iter_close_container(&entry, &props);
    dbus_message_iter_close_container(&settings, &entry);
    dbus_message_iter_close_container(&args, &settings);

    CHECK_EQ_BOOL(dbus_message_iter_init(msg, &args), true);
    DBusMessageIter wireless;
    DBusMessageIter ssid;
    char ssid_str[32] = {0};
    CHECK_EQ_BOOL(dbus_source_dict_value(&args, "802-11-wireless", &wireless), true);
    CHECK_EQ_BOOL(dbus_source_property_value(&wireless, "ssid", &ssid), true);
    CHECK_EQ_BOOL(dbus_source_variant_get_bytes(&ssid, ssid_str, sizeof(ssid_str)), true);
    CHECK_EQ_STR(ssid_str, "my-wifi");
    dbus_message_unref(msg);
  }

  TEST_CASE("pending control requests override the reported status") {
    network_t self = {0};
    network_status_t status = {
        .lan = NETWORK_LINK_CONNECTED,
        .wifi = NETWORK_LINK_DISCONNECTED,
    };

    self.nm_control = (nm_control_t){
        .pending = true,
        .target = NM_CONTROL_LAN,
        .value = false,
    };
    network_nm_apply_control(&self, &status);
    CHECK_EQ_INT(status.lan, NETWORK_LINK_OFF);
    CHECK_EQ_INT(status.wifi, NETWORK_LINK_DISCONNECTED);

    status.lan = NETWORK_LINK_CONNECTED;
    self.nm_control = (nm_control_t){
        .pending = true,
        .target = NM_CONTROL_WIFI,
        .value = false,
    };
    network_nm_apply_control(&self, &status);
    CHECK_EQ_INT(status.lan, NETWORK_LINK_CONNECTED);
    CHECK_EQ_INT(status.wifi, NETWORK_LINK_OFF);

    // Turning on a link that is off shows it as on, but not connected yet.
    self.nm_control.value = true;
    network_nm_apply_control(&self, &status);
    CHECK_EQ_INT(status.wifi, NETWORK_LINK_DISCONNECTED);

    // The state of a link that already is as requested is kept.
    status.wifi = NETWORK_LINK_CONNECTED;
    network_nm_apply_control(&self, &status);
    CHECK_EQ_INT(status.wifi, NETWORK_LINK_CONNECTED);

    // A link that does not exist can not be turned on.
    status.wifi = NETWORK_LINK_ABSENT;
    network_nm_apply_control(&self, &status);
    CHECK_EQ_INT(status.wifi, NETWORK_LINK_ABSENT);

    self.nm_control.pending = false;
    status.lan = status.wifi = NETWORK_LINK_OFF;
    network_nm_apply_control(&self, &status);
    CHECK_EQ_INT(status.lan, NETWORK_LINK_OFF);
    CHECK_EQ_INT(status.wifi, NETWORK_LINK_OFF);
  }

  TEST_CASE("the wired link follows the device state and the autoconnect property") {
    // NetworkManager device states.
    enum { UNMANAGED = 10, UNAVAILABLE = 20, DISCONNECTED = 30, CONFIG = 50, ACTIVATED = 100 };

    // Connected, and still getting an IP configuration.
    CHECK_EQ_INT(network_nm_lan_link(ACTIVATED, true, NM_CONNECTION_MANAGED, true),
                 NETWORK_LINK_CONNECTED);
    CHECK_EQ_INT(network_nm_lan_link(ACTIVATED, true, NM_CONNECTION_MANAGED, false),
                 NETWORK_LINK_DISCONNECTED);
    CHECK_EQ_INT(network_nm_lan_link(CONFIG, true, NM_CONNECTION_MANAGED, false),
                 NETWORK_LINK_DISCONNECTED);

    // The cable is unplugged: the link is on, but not connected.
    CHECK_EQ_INT(network_nm_lan_link(UNAVAILABLE, true, NM_CONNECTION_NONE, false),
                 NETWORK_LINK_DISCONNECTED);

    // Turned off by the user, with the cable plugged in and unplugged.
    CHECK_EQ_INT(network_nm_lan_link(DISCONNECTED, false, NM_CONNECTION_NONE, false),
                 NETWORK_LINK_OFF);
    CHECK_EQ_INT(network_nm_lan_link(UNAVAILABLE, false, NM_CONNECTION_NONE, false),
                 NETWORK_LINK_OFF);

    // Turned off, and the cable was plugged in: NetworkManager shows an external connection.
    CHECK_EQ_INT(network_nm_lan_link(ACTIVATED, false, NM_CONNECTION_EXTERNAL, true),
                 NETWORK_LINK_OFF);

    // An interface that is configured by someone else, and that has not been turned off.
    CHECK_EQ_INT(network_nm_lan_link(ACTIVATED, true, NM_CONNECTION_EXTERNAL, true),
                 NETWORK_LINK_CONNECTED);

    // A connected device that may not connect by itself is still connected.
    CHECK_EQ_INT(network_nm_lan_link(ACTIVATED, false, NM_CONNECTION_MANAGED, true),
                 NETWORK_LINK_CONNECTED);

    // A device that is not managed by NetworkManager.
    CHECK_EQ_INT(network_nm_lan_link(UNMANAGED, true, NM_CONNECTION_NONE, true), NETWORK_LINK_OFF);
  }

  TEST_CASE("only the status properties of the NetworkManager object trigger a query") {
    network_t self = {0};
    CHECK_EQ_BOOL(properties_changed(&self, NM, NM_IFACE, "Devices"), true);
    CHECK_EQ_BOOL(properties_changed(&self, NM, NM_IFACE, "Connectivity"), true);
    CHECK_EQ_BOOL(properties_changed(&self, NM, NM_IFACE, "WirelessEnabled"), true);
    CHECK_EQ_BOOL(properties_changed(&self, NM, NM_IFACE, "State"), false);
    CHECK_EQ_BOOL(properties_changed(&self, NM, NM_IFACE ".Other", "Devices"), false);
  }

  TEST_CASE("only the status properties of the devices trigger a query") {
    network_t self = {0};
    CHECK_EQ_BOOL(properties_changed(&self, NM "/Devices/2", NM_IFACE ".Device", "DeviceType"),
                  true);
    CHECK_EQ_BOOL(properties_changed(&self, NM "/Devices/2", NM_IFACE ".Device", "State"), true);
    CHECK_EQ_BOOL(properties_changed(&self, NM "/Devices/2", NM_IFACE ".Device", "Autoconnect"),
                  true);
    CHECK_EQ_BOOL(properties_changed(&self, NM "/Devices/2", NM_IFACE ".Device", "Ip4Config"),
                  true);
    CHECK_EQ_BOOL(
        properties_changed(&self, NM "/Devices/2", NM_IFACE ".Device", "ActiveConnection"), true);
    CHECK_EQ_BOOL(properties_changed(&self, NM "/Devices/2", NM_IFACE ".Device", "Managed"), false);

    CHECK_EQ_BOOL(properties_changed(&self, NM "/Devices/2", NM_IFACE ".Device.Wired", "Carrier"),
                  false);
    CHECK_EQ_BOOL(
        properties_changed(&self, NM "/Devices/2", NM_IFACE ".Device.Statistics", "RxBytes"),
        false);

    CHECK_EQ_BOOL(properties_changed(
                      &self, NM "/Devices/3", NM_IFACE ".Device.Wireless", "ActiveAccessPoint"),
                  true);
    CHECK_EQ_BOOL(
        properties_changed(&self, NM "/Devices/3", NM_IFACE ".Device.Wireless", "Bitrate"), false);
    CHECK_EQ_BOOL(
        properties_changed(&self, NM "/Devices/3", NM_IFACE ".Device.Wireless", "AccessPoints"),
        false);

    CHECK_EQ_BOOL(properties_changed(&self, NM "/DevicesX", NM_IFACE ".Device", "State"), false);
  }

  TEST_CASE("the strength and SSID of the active access point are applied directly") {
    network_t self = {0};
    snprintf(self.active_ap_path, sizeof(self.active_ap_path), "%s", AP);
    self.raw_status.strength = -1;

    DBusMessage* msg = dbus_message_new_signal(AP, "org.test.Interface", "PropertiesChanged");
    DBusMessageIter args;
    dbus_message_iter_init_append(msg, &args);
    const char* iface = NM_IFACE ".AccessPoint";
    dbus_message_iter_append_basic(&args, DBUS_TYPE_STRING, &iface);
    DBusMessageIter dict;
    dbus_message_iter_open_container(&args, DBUS_TYPE_ARRAY, "{sv}", &dict);
    unsigned char strength = 42;
    append_variant(&dict, "Strength", "y", &strength);
    append_bytes(&dict, "Ssid", "my-wifi", 7);
    dbus_message_iter_close_container(&args, &dict);

    CHECK_EQ_BOOL(network_nm_properties_changed(&self, msg), false);
    CHECK_EQ_INT(self.raw_status.strength, 42);
    CHECK_EQ_STR(self.raw_status.ssid, "my-wifi");

    // The properties of another access point are ignored.
    dbus_message_set_path(msg, NM "/AccessPoint/8");
    self.raw_status.strength = -1;
    CHECK_EQ_BOOL(network_nm_properties_changed(&self, msg), false);
    CHECK_EQ_INT(self.raw_status.strength, -1);

    dbus_message_unref(msg);
  }

  TEST_CASE("other objects and malformed signals are ignored") {
    network_t self = {0};
    CHECK_EQ_BOOL(properties_changed(
                      &self, NM "/ActiveConnection/1", NM_IFACE ".Connection.Active", "StateFlags"),
                  false);
    CHECK_EQ_BOOL(
        properties_changed(&self, NM "/Settings/4", NM_IFACE ".Settings.Connection", "Ssid"),
        false);

    DBusMessage* msg = dbus_message_new_signal(NM, "org.test.Interface", "PropertiesChanged");
    CHECK_EQ_BOOL(network_nm_properties_changed(&self, msg), false);
    dbus_message_unref(msg);
  }
}
