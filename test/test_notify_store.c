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

#include <notify/notify_store.h>

#include <minitest.h>
#include <stdint.h>
#include <string.h>

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

typedef struct {
  int count;
  uint32_t last_id;
  enum notify_close_reason_t last_reason;
  int action_count;
  uint32_t last_action_id;
  const char* last_action;
} listener_log_t;

static void on_closed(void* user_data, uint32_t id, enum notify_close_reason_t reason) {
  listener_log_t* log = (listener_log_t*)user_data;
  log->count++;
  log->last_id = id;
  log->last_reason = reason;
}

static void on_action(void* user_data, uint32_t id, const char* action) {
  listener_log_t* log = (listener_log_t*)user_data;
  log->action_count++;
  log->last_action_id = id;
  log->last_action = action;
}

static const notify_listener_t LISTENER = {.closed = &on_closed, .action = &on_action};

static uint32_t add(notify_store_t* store,
                    uint32_t replaces_id,
                    const char* app_name,
                    const char* summary,
                    const char* body,
                    enum notify_urgency_t urgency) {
  const notify_info_t info = {
      .app_name = app_name, .summary = summary, .body = body, .urgency = urgency};
  return notify_store_add(store, replaces_id, &info);
}

//-------------------------------------------------------------------------------------------------
// Unit tests.
//-------------------------------------------------------------------------------------------------

static void test_add(void) {
  TEST_CASE("Add notifications") {
    notify_store_t* store = notify_store_create();
    CHECK(store != NULL);
    CHECK_EQ_INT(notify_store_count(store), 0);

    const uint32_t id1 = add(store, 0, "app", "first", "body", NOTIFY_URGENCY_LOW);
    const uint32_t id2 = add(store, 0, NULL, "second", NULL, NOTIFY_URGENCY_NORMAL);
    CHECK(id1 != 0);
    CHECK(id2 != 0);
    CHECK(id1 != id2);

    // The newest notification comes first.
    CHECK_EQ_INT(notify_store_count(store), 2);
    CHECK_EQ_STR(notify_store_get(store, 0)->summary, "second");
    CHECK_EQ_STR(notify_store_get(store, 0)->app_name, "");
    CHECK_EQ_STR(notify_store_get(store, 0)->body, "");
    CHECK_EQ_STR(notify_store_get(store, 1)->summary, "first");
    CHECK_EQ_STR(notify_store_get(store, 1)->app_name, "app");
    CHECK(notify_store_get(store, 2) == NULL);
    CHECK(notify_store_get(store, -1) == NULL);

    notify_store_destroy(store);
  }
}

static void test_replace(void) {
  TEST_CASE("Replace a notification") {
    notify_store_t* store = notify_store_create();
    const uint32_t id1 = add(store, 0, "app", "a", "", NOTIFY_URGENCY_NORMAL);
    const uint32_t id2 = add(store, 0, "app", "b", "", NOTIFY_URGENCY_NORMAL);
    notify_store_mark_read(store);

    // Replacing keeps the id, and makes the notification the newest, unread one.
    CHECK_EQ_INT((int)add(store, id1, "app", "a2", "", NOTIFY_URGENCY_NORMAL), (int)id1);
    CHECK_EQ_INT(notify_store_count(store), 2);
    CHECK_EQ_STR(notify_store_get(store, 0)->summary, "a2");
    CHECK_EQ_INT((int)notify_store_get(store, 1)->id, (int)id2);
    CHECK_EQ_INT(notify_store_unread(store), 1);

    // Replacing an unknown id adds a new notification.
    const uint32_t id3 = add(store, 12345, "app", "c", "", NOTIFY_URGENCY_NORMAL);
    CHECK(id3 != 0 && id3 != id1 && id3 != id2);
    CHECK_EQ_INT(notify_store_count(store), 3);

    notify_store_destroy(store);
  }
}

static void test_remove_and_clear(void) {
  TEST_CASE("Remove and clear") {
    listener_log_t log = {0};
    notify_store_t* store = notify_store_create();
    notify_store_set_listener(store, &LISTENER, &log);
    (void)add(store, 0, "app", "a", "", NOTIFY_URGENCY_NORMAL);
    const uint32_t id2 = add(store, 0, "app", "b", "", NOTIFY_URGENCY_NORMAL);
    (void)add(store, 0, "app", "c", "", NOTIFY_URGENCY_NORMAL);
    CHECK_EQ_INT(log.count, 0);

    CHECK(notify_store_remove(store, id2, NOTIFY_CLOSE_CLOSED));
    CHECK_EQ_INT(log.count, 1);
    CHECK_EQ_INT((int)log.last_id, (int)id2);
    CHECK_EQ_INT((int)log.last_reason, NOTIFY_CLOSE_CLOSED);
    CHECK_EQ_INT(notify_store_count(store), 2);
    CHECK_EQ_STR(notify_store_get(store, 0)->summary, "c");
    CHECK_EQ_STR(notify_store_get(store, 1)->summary, "a");

    // Removing an unknown id does nothing.
    CHECK(!notify_store_remove(store, id2, NOTIFY_CLOSE_CLOSED));
    CHECK_EQ_INT(log.count, 1);

    notify_store_clear(store);
    CHECK_EQ_INT(notify_store_count(store), 0);
    CHECK_EQ_INT(log.count, 3);
    CHECK_EQ_INT((int)log.last_reason, NOTIFY_CLOSE_DISMISSED);

    notify_store_destroy(store);
  }
}

static void test_overflow(void) {
  TEST_CASE("Full store drops the oldest notification") {
    listener_log_t log = {0};
    notify_store_t* store = notify_store_create();
    notify_store_set_listener(store, &LISTENER, &log);
    const uint32_t first = add(store, 0, "app", "first", "", NOTIFY_URGENCY_NORMAL);
    for (int k = 1; k < NOTIFY_STORE_CAPACITY; ++k) {
      (void)add(store, 0, "app", "x", "", NOTIFY_URGENCY_NORMAL);
    }
    CHECK_EQ_INT(notify_store_count(store), NOTIFY_STORE_CAPACITY);
    CHECK_EQ_INT(log.count, 0);

    (void)add(store, 0, "app", "last", "", NOTIFY_URGENCY_NORMAL);
    CHECK_EQ_INT(notify_store_count(store), NOTIFY_STORE_CAPACITY);
    CHECK_EQ_INT(log.count, 1);
    CHECK_EQ_INT((int)log.last_id, (int)first);
    CHECK_EQ_INT((int)log.last_reason, NOTIFY_CLOSE_EXPIRED);
    CHECK_EQ_STR(notify_store_get(store, 0)->summary, "last");

    notify_store_destroy(store);
  }
}

static void test_unread(void) {
  TEST_CASE("Unread and critical") {
    notify_store_t* store = notify_store_create();
    (void)add(store, 0, "app", "a", "", NOTIFY_URGENCY_NORMAL);
    (void)add(store, 0, "app", "b", "", NOTIFY_URGENCY_CRITICAL);
    CHECK_EQ_INT(notify_store_unread(store), 2);
    CHECK(notify_store_unread_critical(store));

    notify_store_mark_read(store);
    CHECK_EQ_INT(notify_store_unread(store), 0);
    CHECK(!notify_store_unread_critical(store));

    notify_store_destroy(store);
  }
}

static void test_long_text(void) {
  TEST_CASE("Long texts are truncated at a codepoint boundary") {
    notify_store_t* store = notify_store_create();
    char text[3000];
    // "ö" is two bytes, so the 1024 byte limit falls in the middle of a codepoint.
    size_t len = 0;
    text[len++] = 'x';
    while (len + 2 < sizeof(text)) {
      text[len++] = (char)0xc3;
      text[len++] = (char)0xb6;
    }
    text[len] = 0;
    (void)add(store, 0, "app", text, "", NOTIFY_URGENCY_NORMAL);
    const char* summary = notify_store_get(store, 0)->summary;
    CHECK_EQ_INT((int)strlen(summary), 1023);
    CHECK_EQ_INT((int)(unsigned char)summary[1022], 0xb6);

    notify_store_destroy(store);
  }
}

static void test_stack_tag(void) {
  TEST_CASE("Notifications with the same stack tag replace each other") {
    notify_store_t* store = notify_store_create();
    const notify_info_t vol1 = {.summary = "Volume 10%", .tag = "volume"};
    const notify_info_t vol2 = {.summary = "Volume 20%", .tag = "volume"};
    const notify_info_t other = {.summary = "Other"};
    const uint32_t id1 = notify_store_add(store, 0, &vol1);
    (void)notify_store_add(store, 0, &other);
    const uint32_t id2 = notify_store_add(store, 0, &vol2);
    CHECK_EQ_INT((int)id2, (int)id1);
    CHECK_EQ_INT(notify_store_count(store), 2);
    CHECK_EQ_STR(notify_store_get(store, 0)->summary, "Volume 20%");
    CHECK_EQ_STR(notify_store_get(store, 1)->summary, "Other");

    // Notifications without a tag never replace each other.
    (void)notify_store_add(store, 0, &other);
    CHECK_EQ_INT(notify_store_count(store), 3);

    notify_store_destroy(store);
  }
}

static void test_activate(void) {
  TEST_CASE("Activate notifications") {
    listener_log_t log = {0};
    notify_store_t* store = notify_store_create();
    notify_store_set_listener(store, &LISTENER, &log);
    const notify_info_t plain = {.summary = "plain"};
    const notify_info_t action = {.summary = "action", .has_default_action = true};
    const notify_info_t resident = {
        .summary = "resident", .has_default_action = true, .resident = true};
    const uint32_t plain_id = notify_store_add(store, 0, &plain);
    const uint32_t action_id = notify_store_add(store, 0, &action);
    const uint32_t resident_id = notify_store_add(store, 0, &resident);

    // Without a default action, the notification is just dismissed.
    notify_store_activate(store, plain_id);
    CHECK_EQ_INT(log.action_count, 0);
    CHECK_EQ_INT(log.count, 1);
    CHECK_EQ_INT((int)log.last_reason, NOTIFY_CLOSE_DISMISSED);

    // The default action is invoked, and the notification is dismissed.
    notify_store_activate(store, action_id);
    CHECK_EQ_INT(log.action_count, 1);
    CHECK_EQ_INT((int)log.last_action_id, (int)action_id);
    CHECK_EQ_STR(log.last_action, "default");
    CHECK_EQ_INT(log.count, 2);
    CHECK_EQ_INT((int)log.last_id, (int)action_id);

    // A resident notification is kept.
    notify_store_activate(store, resident_id);
    CHECK_EQ_INT(log.action_count, 2);
    CHECK_EQ_INT(log.count, 2);
    CHECK_EQ_INT(notify_store_count(store), 1);

    // Unknown ids are ignored.
    notify_store_activate(store, 12345);
    CHECK_EQ_INT(log.action_count, 2);
    CHECK_EQ_INT(log.count, 2);

    notify_store_destroy(store);
  }
}

static void test_new_id(void) {
  TEST_CASE("Allocated ids are unique") {
    notify_store_t* store = notify_store_create();
    const uint32_t id1 = add(store, 0, "app", "a", "", NOTIFY_URGENCY_NORMAL);
    const uint32_t id2 = notify_store_new_id(store);
    const uint32_t id3 = add(store, 0, "app", "b", "", NOTIFY_URGENCY_NORMAL);
    CHECK(id2 != 0 && id2 != id1 && id3 != id2 && id3 != id1);
    CHECK_EQ_INT(notify_store_count(store), 2);
    notify_store_destroy(store);
  }
}

static void test_popups(void) {
  TEST_CASE("New notifications are shown as popups") {
    notify_store_t* store = notify_store_create();
    CHECK_EQ_INT(notify_store_popup_count(store), 0);
    const uint32_t id1 = add(store, 0, "app", "a", "", NOTIFY_URGENCY_NORMAL);
    const uint32_t id2 = add(store, 0, "app", "b", "", NOTIFY_URGENCY_NORMAL);
    CHECK_EQ_INT(notify_store_popup_count(store), 2);
    CHECK_EQ_INT((int)notify_store_get_popup(store, 0)->id, (int)id2);
    CHECK_EQ_INT((int)notify_store_get_popup(store, 1)->id, (int)id1);
    CHECK(notify_store_get_popup(store, 2) == NULL);

    // Ending a popup keeps the notification in the list.
    notify_store_end_popup(store, id2);
    CHECK_EQ_INT(notify_store_popup_count(store), 1);
    CHECK_EQ_INT((int)notify_store_get_popup(store, 0)->id, (int)id1);
    CHECK_EQ_INT(notify_store_count(store), 2);

    // Replacing a notification shows it again, with a new revision.
    const uint32_t revision = notify_store_get(store, 0)->revision;
    (void)add(store, id2, "app", "b2", "", NOTIFY_URGENCY_NORMAL);
    CHECK_EQ_INT(notify_store_popup_count(store), 2);
    CHECK(notify_store_get_popup(store, 0)->revision != revision);

    notify_store_end_popups(store);
    CHECK_EQ_INT(notify_store_popup_count(store), 0);
    CHECK_EQ_INT(notify_store_count(store), 2);

    notify_store_destroy(store);
  }

  TEST_CASE("The number of popups is limited") {
    notify_store_t* store = notify_store_create();
    const uint32_t first = add(store, 0, "app", "first", "", NOTIFY_URGENCY_NORMAL);
    for (int k = 0; k < NOTIFY_STORE_MAX_POPUPS; ++k) {
      (void)add(store, 0, "app", "x", "", NOTIFY_URGENCY_NORMAL);
    }
    CHECK_EQ_INT(notify_store_popup_count(store), NOTIFY_STORE_MAX_POPUPS);
    CHECK(!notify_store_get(store, NOTIFY_STORE_MAX_POPUPS)->popup);
    CHECK_EQ_INT((int)notify_store_get(store, NOTIFY_STORE_MAX_POPUPS)->id, (int)first);
    notify_store_destroy(store);
  }
}

static void test_transient(void) {
  TEST_CASE("Transient notifications are only shown as popups") {
    listener_log_t log = {0};
    notify_store_t* store = notify_store_create();
    notify_store_set_listener(store, &LISTENER, &log);
    const notify_info_t transient = {.summary = "transient", .transient = true};
    (void)add(store, 0, "app", "listed", "", NOTIFY_URGENCY_CRITICAL);
    const uint32_t id = notify_store_add(store, 0, &transient);
    CHECK(id != 0);
    CHECK_EQ_INT(notify_store_count(store), 1);
    CHECK_EQ_INT(notify_store_unread(store), 1);
    CHECK_EQ_STR(notify_store_get(store, 0)->summary, "listed");
    CHECK_EQ_INT(notify_store_popup_count(store), 2);
    CHECK_EQ_STR(notify_store_get_popup(store, 0)->summary, "transient");

    // Clearing the list keeps the transient notification.
    notify_store_clear(store);
    CHECK_EQ_INT(log.count, 1);
    CHECK_EQ_INT(notify_store_count(store), 0);
    CHECK_EQ_INT(notify_store_popup_count(store), 1);

    // When the popup ends, the transient notification expires.
    notify_store_end_popup(store, id);
    CHECK_EQ_INT(log.count, 2);
    CHECK_EQ_INT((int)log.last_id, (int)id);
    CHECK_EQ_INT((int)log.last_reason, NOTIFY_CLOSE_EXPIRED);
    CHECK_EQ_INT(notify_store_popup_count(store), 0);

    notify_store_destroy(store);
  }
}

static void test_do_not_disturb(void) {
  TEST_CASE("Do not disturb") {
    notify_store_t* store = notify_store_create();
    CHECK(!notify_store_do_not_disturb(store));
    (void)add(store, 0, "app", "normal", "", NOTIFY_URGENCY_NORMAL);
    (void)add(store, 0, "app", "critical", "", NOTIFY_URGENCY_CRITICAL);
    CHECK_EQ_INT(notify_store_popup_count(store), 2);

    // Turning it on ends the popups that are not critical.
    const uint32_t generation = notify_store_generation(store);
    notify_store_set_do_not_disturb(store, true);
    CHECK(notify_store_do_not_disturb(store));
    CHECK(notify_store_generation(store) != generation);
    CHECK_EQ_INT(notify_store_popup_count(store), 1);
    CHECK_EQ_STR(notify_store_get_popup(store, 0)->summary, "critical");

    // Only critical notifications are shown as popups.
    CHECK(!notify_store_shows_popups(store, NOTIFY_URGENCY_NORMAL));
    CHECK(notify_store_shows_popups(store, NOTIFY_URGENCY_CRITICAL));
    (void)add(store, 0, "app", "quiet", "", NOTIFY_URGENCY_NORMAL);
    CHECK_EQ_INT(notify_store_popup_count(store), 1);
    CHECK_EQ_INT(notify_store_count(store), 3);
    CHECK_EQ_INT(notify_store_unread(store), 3);

    notify_store_set_do_not_disturb(store, false);
    CHECK(notify_store_shows_popups(store, NOTIFY_URGENCY_NORMAL));

    // Without popups, no notification is shown as a popup.
    notify_store_set_popups_enabled(store, false);
    CHECK(!notify_store_shows_popups(store, NOTIFY_URGENCY_CRITICAL));
    (void)add(store, 0, "app", "hidden", "", NOTIFY_URGENCY_CRITICAL);
    CHECK_EQ_INT(notify_store_popup_count(store), 1);

    notify_store_destroy(store);
  }
}

TEST_MAIN("notify store") {
  test_add();
  test_replace();
  test_remove_and_clear();
  test_overflow();
  test_unread();
  test_long_text();
  test_stack_tag();
  test_activate();
  test_new_id();
  test_popups();
  test_transient();
  test_do_not_disturb();
}
