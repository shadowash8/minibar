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
#ifndef MINIBAR_DBUS_SOURCE_H_
#define MINIBAR_DBUS_SOURCE_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <dbus/dbus.h>

#include <base/throttle.h>

/// @brief A callback that is called when the connection state changes.
typedef void (*dbus_source_fn_t)(void* user_data);

/// @brief The description of a D-Bus source.
///
/// The description must outlive the source.
typedef struct {
  /// The bus to connect to (DBUS_BUS_SYSTEM or DBUS_BUS_SESSION).
  DBusBusType bus_type;
  /// The signals to receive (may be NULL).
  const char* const* match_rules;
  /// The number of signal match rules.
  int num_match_rules;
  /// Called for every incoming message (may be NULL).
  DBusHandleMessageFunction filter;
  /// Called when the source has connected (may be NULL).
  dbus_source_fn_t on_connected;
  /// Called when the connection is lost or closed (may be NULL).
  dbus_source_fn_t on_disconnected;
  /// The time between connection attempts, in milliseconds.
  uint32_t retry_interval_ms;
} dbus_source_desc_t;

/// @brief A private D-Bus connection that is an event source of the main loop.
///
/// The connection is opened by dbus_source_update(), and opened again (throttled) when it has been
/// lost. Incoming messages are dispatched (to the message filter) as soon as they arrive. Method
/// calls are sent with dbus_source_call(), and their replies are handled by the same dispatch. A
/// call that is never answered times out after its timeout.
///
/// The callbacks are only called from the main loop thread: from dbus_source_update(), and when the
/// connection is readable.
typedef struct {
  const dbus_source_desc_t* desc;
  void* user_data;       ///< Passed to the functions of desc.
  DBusConnection* conn;  ///< NULL while disconnected.
  int watch_fd;          ///< The watched connection file descriptor (-1 if none).
  int num_pending;       ///< The number of method calls that are waiting for a reply.
  throttle_t retry;
} dbus_source_t;

/// @brief Initialize a source.
///
/// The source is not connected until dbus_source_update() is called.
/// @param self The source instance.
/// @param desc The description of the source (must outlive the source).
/// @param user_data Data that is passed to the functions of the description.
void dbus_source_init(dbus_source_t* self, const dbus_source_desc_t* desc, void* user_data);

/// @brief Close the connection.
///
/// on_disconnected is called if the connection was open.
/// @param self The source instance.
void dbus_source_close(dbus_source_t* self);

/// @brief Handle what is driven by time.
///
/// This connects, and handles the timeouts of the method calls. It requests a wake-up of the main
/// loop for the next time that it needs to be called (see base/wake.h).
/// @param self The source instance.
/// @param now_ms The current monotonic time in milliseconds (see time_now_ms()).
void dbus_source_update(dbus_source_t* self, uint64_t now_ms);

/// @brief Dispatch the messages that have already been received.
///
/// This is useful e.g. while waiting for the reply of a blocking call.
/// @param self The source instance.
void dbus_source_dispatch(dbus_source_t* self);

/// @brief Send a method call and wait for its reply asynchronously.
///
/// Takes ownership of msg. When the reply has arrived (or the call has failed or timed out), notify
/// is called with the pending call. If the call could not be sent at all, notify is called with a
/// NULL pending call, so that the caller can always clear its pending state in one place.
/// free_user_data (may be NULL) is called for user_data when the call is done, also if it could not
/// be sent.
/// @param self The source instance.
/// @param msg The message to send (ownership is transferred).
/// @param timeout_ms The timeout in milliseconds, or DBUS_TIMEOUT_USE_DEFAULT.
/// @param notify The function that is called when the call is done.
/// @param user_data Data that is passed to notify.
/// @param free_user_data Called for user_data when the call is done (may be NULL).
/// @returns true if the call was sent.
///
/// Auto-start behavior is controlled by the caller, e.g. with dbus_message_set_auto_start() on msg
/// before calling this function.
bool dbus_source_call(dbus_source_t* self,
                      DBusMessage* msg,
                      int timeout_ms,
                      DBusPendingCallNotifyFunction notify,
                      void* user_data,
                      DBusFreeFunction free_user_data);

/// @brief Send a method call without waiting for its reply.
///
/// Takes ownership of msg, and does not keep it. This is intended for actions where the reply is
/// not needed (e.g. power operations).
/// @param self The source instance.
/// @param msg The message to send (ownership is transferred).
/// @returns true if the message was sent.
bool dbus_source_send(dbus_source_t* self, DBusMessage* msg);

/// @brief Build an org.freedesktop.DBus.Properties.Get message.
///
/// The caller owns the returned message and shall pass it to dbus_source_call() (or unref it).
/// @param destination The bus name of the service.
/// @param path The object path.
/// @param iface The interface that the property belongs to.
/// @param property The property name.
/// @returns the message, or NULL on allocation failure.
DBusMessage* dbus_source_properties_get(const char* destination,
                                        const char* path,
                                        const char* iface,
                                        const char* property);

/// @brief Build an org.freedesktop.DBus.Properties.GetAll message.
///
/// The caller owns the returned message and shall pass it to dbus_source_call() (or unref it).
/// @param destination The bus name of the service.
/// @param path The object path.
/// @param iface The interface that the properties belong to.
/// @returns the message, or NULL on allocation failure.
DBusMessage* dbus_source_properties_get_all(const char* destination,
                                            const char* path,
                                            const char* iface);

/// @brief Build an org.freedesktop.DBus.Properties.Set message for a boolean property.
///
/// The caller owns the returned message and shall pass it to dbus_source_call() (or unref it).
/// @param destination The bus name of the service.
/// @param path The object path.
/// @param iface The interface that the property belongs to.
/// @param property The property name.
/// @param value The new property value.
/// @returns the message, or NULL on allocation failure.
DBusMessage* dbus_source_properties_set_bool(const char* destination,
                                             const char* path,
                                             const char* iface,
                                             const char* property,
                                             bool value);

/// @brief Build an org.freedesktop.DBus.Properties.Set message for a string property.
///
/// The caller owns the returned message and shall pass it to dbus_source_call() (or unref it).
/// @param destination The bus name of the service.
/// @param path The object path.
/// @param iface The interface that the property belongs to.
/// @param property The property name.
/// @param value The new property value.
/// @returns the message, or NULL on allocation failure.
DBusMessage* dbus_source_properties_set_string(const char* destination,
                                               const char* path,
                                               const char* iface,
                                               const char* property,
                                               const char* value);

/// @brief Find a key in a dictionary with string keys (e.g. a{sv} or a{sa{sv}}).
///
/// @param dict An iterator that points at the array.
/// @param key The key to look for.
/// @param value On success, left at the dictionary entry's value.
/// @returns false if the key was not found or the dictionary is malformed.
bool dbus_source_dict_value(DBusMessageIter* dict, const char* key, DBusMessageIter* value);

/// @brief Find a property in an a{sv} dictionary (as returned by Properties.GetAll).
///
/// This is like dbus_source_dict_value(), but @p value is left at the variant's contained value.
/// @param dict An iterator that points at the array.
/// @param key The property name.
/// @param value On success, left at the contained value.
/// @returns false if the key was not found or the value is not a variant.
bool dbus_source_property_value(DBusMessageIter* dict, const char* key, DBusMessageIter* value);

/// @brief Extract a uint32_t that dbus_source_property_value() left in a value.
///
/// This also accepts INT32 and BYTE, which some D-Bus services use for small unsigned values.
/// @param value The value iterator.
/// @param out The extracted value.
/// @returns true on success.
bool dbus_source_variant_get_uint32(DBusMessageIter* value, uint32_t* out);

/// @brief Extract a boolean that dbus_source_property_value() left in a value.
/// @param value The value iterator.
/// @param out The extracted value.
/// @returns true on success.
bool dbus_source_variant_get_bool(DBusMessageIter* value, bool* out);

/// @brief Extract a string that dbus_source_property_value() left in a value.
///
/// The string is owned by the message.
/// @param value The value iterator.
/// @param out The extracted string.
/// @returns true on success.
bool dbus_source_variant_get_string(DBusMessageIter* value, const char** out);

/// @brief Extract an object path that dbus_source_property_value() left in a value.
///
/// The path is owned by the message.
/// @param value The value iterator.
/// @param out The extracted object path.
/// @returns true on success.
bool dbus_source_variant_get_object_path(DBusMessageIter* value, const char** out);

/// @brief Extract an array of bytes (e.g. an SSID) into a NUL-terminated string.
///
/// The array is truncated if it does not fit in @p out_len bytes.
/// @param value The value iterator.
/// @param out The destination buffer.
/// @param out_len The size of the destination buffer.
/// @returns false if the value is not a byte array.
bool dbus_source_variant_get_bytes(DBusMessageIter* value, char* out, size_t out_len);

/// @brief Log the error name of a failed reply.
///
/// This is a no-op for a NULL reply, i.e. a call that could not be sent.
/// @param reply The reply to log.
/// @param context A description of the failed operation.
void dbus_source_log_reply_error(DBusMessage* reply, const char* context);

#endif  // MINIBAR_DBUS_SOURCE_H_
