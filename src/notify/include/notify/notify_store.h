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

#ifndef MINIBAR_NOTIFY_STORE_H_
#define MINIBAR_NOTIFY_STORE_H_

#include <stdbool.h>
#include <stdint.h>

/// @brief Maximum number of notifications kept in a store (the oldest ones are dropped).
#define NOTIFY_STORE_CAPACITY 32

/// @brief Notification urgency level (as defined by the desktop notifications specification).
enum notify_urgency_t {
  NOTIFY_URGENCY_LOW = 0,       ///< Low urgency.
  NOTIFY_URGENCY_NORMAL = 1,    ///< Normal urgency (default).
  NOTIFY_URGENCY_CRITICAL = 2,  ///< Critical urgency.
};

/// @brief The reason why a notification was closed (as defined by the specification).
enum notify_close_reason_t {
  NOTIFY_CLOSE_EXPIRED = 1,    ///< The notification expired (or was dropped from a full store).
  NOTIFY_CLOSE_DISMISSED = 2,  ///< The notification was dismissed by the user.
  NOTIFY_CLOSE_CLOSED = 3,     ///< The notification was closed by a CloseNotification call.
};

/// @brief A notification.
typedef struct {
  uint32_t id;                    ///< Unique notification id (never 0).
  char* app_name;                 ///< Name of the sending application (may be empty).
  char* summary;                  ///< Summary text (may be empty).
  char* body;                     ///< Body text (may be empty).
  char* tag;                      ///< Stack tag (may be empty, see notify_info_t).
  enum notify_urgency_t urgency;  ///< Urgency level.
  bool has_default_action;        ///< true if the notification has a "default" action.
  bool resident;                  ///< true if the notification is kept when its action is invoked.
  bool unread;                    ///< true until the user has seen the notification.
} notify_entry_t;

/// @brief Information about a new notification (see notify_store_add()).
///
/// NULL strings are treated as empty strings.
typedef struct {
  const char* app_name;           ///< Name of the sending application.
  const char* summary;            ///< Summary text.
  const char* body;               ///< Body text.
  const char* tag;                ///< Stack tag: replaces an existing notification with the same
                                  ///< (non-empty) tag.
  enum notify_urgency_t urgency;  ///< Urgency level.
  bool has_default_action;        ///< true if the notification has a "default" action.
  bool resident;                  ///< true if the notification is kept when its action is invoked.
} notify_info_t;

/// @brief Opaque type for a notification store.
///
/// The store holds the most recent notifications, and is shared between the D-Bus notification
/// server (that adds notifications) and the UI (that shows, activates and dismisses them).
typedef struct notify_store_s notify_store_t;

/// @brief Callbacks that report user and store events to the notification server (all optional).
typedef struct {
  /// @brief A notification was removed from the store.
  /// @param user_data The user data passed to notify_store_set_listener().
  /// @param id The id of the removed notification.
  /// @param reason Why the notification was removed.
  void (*closed)(void* user_data, uint32_t id, enum notify_close_reason_t reason);

  /// @brief The user invoked an action of a notification.
  /// @param user_data The user data passed to notify_store_set_listener().
  /// @param id The id of the notification.
  /// @param action The key of the invoked action (e.g. "default").
  void (*action)(void* user_data, uint32_t id, const char* action);
} notify_listener_t;

/// @brief Create an empty notification store.
/// @returns A new store, or NULL on failure.
notify_store_t* notify_store_create(void);

/// @brief Destroy a notification store (the listener is not invoked).
/// @param self The store (may be NULL).
void notify_store_destroy(notify_store_t* self);

/// @brief Set the listener that is told about removed notifications and invoked actions.
/// @param self The store.
/// @param listener The listener (copied), or NULL to remove it.
/// @param user_data User data passed to the listener callbacks.
void notify_store_set_listener(notify_store_t* self,
                               const notify_listener_t* listener,
                               void* user_data);

/// @brief Allocate a notification id without adding a notification (e.g. for a notification that
/// is not stored).
/// @param self The store.
/// @returns A new id that is not used by any notification in the store, or 0 on failure.
uint32_t notify_store_new_id(notify_store_t* self);

/// @brief Add a notification, or replace an existing one.
///
/// A notification replaces an existing notification with the id @p replaces_id or, if there is
/// none, an existing notification with the same stack tag. A new or replaced notification becomes
/// the newest, unread notification. If the store is full, the oldest notification is dropped
/// (with reason NOTIFY_CLOSE_EXPIRED).
/// @param self The store.
/// @param replaces_id Id of the notification to replace, or 0.
/// @param info The notification (the strings are copied).
/// @returns The id of the notification, or 0 on failure.
uint32_t notify_store_add(notify_store_t* self, uint32_t replaces_id, const notify_info_t* info);

/// @brief Remove a notification.
/// @param self The store.
/// @param id The id of the notification to remove.
/// @param reason The reason (passed to the listener).
/// @returns true if the notification was found and removed.
bool notify_store_remove(notify_store_t* self, uint32_t id, enum notify_close_reason_t reason);

/// @brief Activate a notification (i.e. the user clicked it).
///
/// Invokes the "default" action of the notification, if it has one. The notification is then
/// removed (with reason NOTIFY_CLOSE_DISMISSED), unless it is resident and has a default action.
/// @param self The store.
/// @param id The id of the notification.
void notify_store_activate(notify_store_t* self, uint32_t id);

/// @brief Remove all notifications (with reason NOTIFY_CLOSE_DISMISSED).
/// @param self The store.
void notify_store_clear(notify_store_t* self);

/// @brief Mark all notifications as read.
/// @param self The store.
void notify_store_mark_read(notify_store_t* self);

/// @brief Get the number of notifications in the store.
/// @param self The store (may be NULL).
/// @returns The number of notifications.
int notify_store_count(const notify_store_t* self);

/// @brief Get a notification.
/// @param self The store.
/// @param index The index of the notification (0 is the newest).
/// @returns The notification (valid until the store is next modified), or NULL if @p index is
/// out of range.
const notify_entry_t* notify_store_get(const notify_store_t* self, int index);

/// @brief Get the number of unread notifications.
/// @param self The store (may be NULL).
/// @returns The number of unread notifications.
int notify_store_unread(const notify_store_t* self);

/// @brief Check whether there is an unread critical notification.
/// @param self The store (may be NULL).
/// @returns true if at least one unread notification has critical urgency.
bool notify_store_unread_critical(const notify_store_t* self);

/// @brief Get the store generation (incremented every time the store is modified).
/// @param self The store (may be NULL).
/// @returns The current generation.
uint32_t notify_store_generation(const notify_store_t* self);

#endif  // MINIBAR_NOTIFY_STORE_H_
