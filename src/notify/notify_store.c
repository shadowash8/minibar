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

#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// Maximum length of a stored text (bytes). Longer texts are truncated.
#define MAX_TEXT_LEN 1024

struct notify_store_s {
  notify_entry_t entries[NOTIFY_STORE_CAPACITY];  // Oldest first.
  int count;
  uint32_t next_id;
  uint32_t next_revision;
  uint32_t generation;
  bool popups_disabled;
  bool do_not_disturb;
  notify_listener_t listener;
  void* listener_user_data;
};

// Copy a text, truncated to MAX_TEXT_LEN bytes (at a UTF-8 codepoint boundary).
static char* copy_text(const char* text) {
  if (text == NULL) {
    text = "";
  }
  size_t len = strlen(text);
  if (len > MAX_TEXT_LEN) {
    len = MAX_TEXT_LEN;
    while (len > 0 && (((unsigned char)text[len]) & 0xc0U) == 0x80U) {
      --len;
    }
  }
  return strndup(text, len);
}

static void free_entry(notify_entry_t* entry) {
  free(entry->app_name);
  free(entry->summary);
  free(entry->body);
  free(entry->tag);
  *entry = (notify_entry_t){0};
}

static int find_index(const notify_store_t* self, uint32_t id) {
  for (int k = 0; k < self->count; ++k) {
    if (self->entries[k].id == id) {
      return k;
    }
  }
  return -1;
}

static int find_tag_index(const notify_store_t* self, const char* tag) {
  for (int k = 0; tag[0] != 0 && k < self->count; ++k) {
    if (strcmp(self->entries[k].tag, tag) == 0) {
      return k;
    }
  }
  return -1;
}

// Get the array index of the n:th newest entry that is listed (or a popup), or -1 if there is no
// such entry.
static int nth_newest_index(const notify_store_t* self, int n, bool popups) {
  for (int k = self->count - 1; n >= 0 && k >= 0; --k) {
    const notify_entry_t* entry = &self->entries[k];
    if ((popups ? entry->popup : !entry->transient) && n-- == 0) {
      return k;
    }
  }
  return -1;
}

// Remove the entry at the given index (keeping the order of the remaining entries).
static void remove_at(notify_store_t* self, int index) {
  self->generation++;
  free_entry(&self->entries[index]);
  memmove(&self->entries[index],
          &self->entries[index + 1],
          (size_t)(self->count - index - 1) * sizeof(notify_entry_t));
  self->count--;
  self->entries[self->count] = (notify_entry_t){0};
}

static void notify_closed(notify_store_t* self, uint32_t id, enum notify_close_reason_t reason) {
  if (self->listener.closed != NULL) {
    self->listener.closed(self->listener_user_data, id, reason);
  }
}

static uint32_t allocate_id(notify_store_t* self) {
  // Ids are never 0, and never collide with an id in the store (even after wrapping around).
  do {
    self->next_id++;
  } while (self->next_id == 0 || find_index(self, self->next_id) >= 0);
  return self->next_id;
}

// End the popup of the entry at the given index. A transient entry is removed.
static void end_popup_at(notify_store_t* self, int index) {
  notify_entry_t* entry = &self->entries[index];
  if (!entry->popup) {
    return;
  }
  entry->popup = false;
  self->generation++;
  if (entry->transient) {
    const uint32_t id = entry->id;
    remove_at(self, index);
    notify_closed(self, id, NOTIFY_CLOSE_EXPIRED);
  }
}

notify_store_t* notify_store_create(void) {
  return (notify_store_t*)calloc(1, sizeof(notify_store_t));
}

void notify_store_destroy(notify_store_t* self) {
  if (self == NULL) {
    return;
  }
  for (int k = 0; k < self->count; ++k) {
    free_entry(&self->entries[k]);
  }
  free(self);
}

void notify_store_set_listener(notify_store_t* self,
                               const notify_listener_t* listener,
                               void* user_data) {
  if (self == NULL) {
    return;
  }
  self->listener = listener != NULL ? *listener : (notify_listener_t){0};
  self->listener_user_data = user_data;
}

uint32_t notify_store_new_id(notify_store_t* self) {
  return self != NULL ? allocate_id(self) : 0;
}

uint32_t notify_store_add(notify_store_t* self, uint32_t replaces_id, const notify_info_t* info) {
  if (self == NULL || info == NULL) {
    return 0;
  }

  notify_entry_t entry = {
      .app_name = copy_text(info->app_name),
      .summary = copy_text(info->summary),
      .body = copy_text(info->body),
      .tag = copy_text(info->tag),
      .urgency = info->urgency,
      .has_default_action = info->has_default_action,
      .resident = info->resident,
      .unread = true,
      .transient = info->transient,
      .popup = notify_store_shows_popups(self, info->urgency),
      .timeout_ms = info->timeout_ms,
      .time = (int64_t)time(NULL),
      .revision = ++self->next_revision,
  };
  if (entry.app_name == NULL || entry.summary == NULL || entry.body == NULL || entry.tag == NULL) {
    free_entry(&entry);
    return 0;
  }

  // Replace an existing notification, by id or by stack tag (it is moved to the newest position).
  int replace_index = replaces_id != 0 ? find_index(self, replaces_id) : -1;
  if (replace_index < 0) {
    replace_index = find_tag_index(self, entry.tag);
  }
  if (replace_index >= 0) {
    entry.id = self->entries[replace_index].id;
    remove_at(self, replace_index);
  } else {
    entry.id = allocate_id(self);
  }

  // Drop the oldest notification if the store is full.
  uint32_t dropped_id = 0;
  if (self->count == NOTIFY_STORE_CAPACITY) {
    dropped_id = self->entries[0].id;
    remove_at(self, 0);
  }

  self->entries[self->count++] = entry;
  self->generation++;

  if (dropped_id != 0) {
    notify_closed(self, dropped_id, NOTIFY_CLOSE_EXPIRED);
  }

  // Limit the number of popups (the oldest popups end).
  int index = nth_newest_index(self, NOTIFY_STORE_MAX_POPUPS, true);
  while (index >= 0) {
    end_popup_at(self, index);
    index = nth_newest_index(self, NOTIFY_STORE_MAX_POPUPS, true);
  }

  return entry.id;
}

bool notify_store_remove(notify_store_t* self, uint32_t id, enum notify_close_reason_t reason) {
  if (self == NULL) {
    return false;
  }
  const int index = find_index(self, id);
  if (index < 0) {
    return false;
  }
  remove_at(self, index);
  notify_closed(self, id, reason);
  return true;
}

void notify_store_activate(notify_store_t* self, uint32_t id) {
  if (self == NULL) {
    return;
  }
  const int index = find_index(self, id);
  if (index < 0) {
    return;
  }
  const notify_entry_t* entry = &self->entries[index];
  const bool has_default_action = entry->has_default_action;
  if (has_default_action && self->listener.action != NULL) {
    self->listener.action(self->listener_user_data, id, "default");
  }
  if (!has_default_action || !entry->resident) {
    (void)notify_store_remove(self, id, NOTIFY_CLOSE_DISMISSED);
  }
}

void notify_store_clear(notify_store_t* self) {
  if (self == NULL) {
    return;
  }

  // Remove the listed entries (keeping the transient ones), and report them afterwards.
  uint32_t ids[NOTIFY_STORE_CAPACITY];
  int num_removed = 0;
  int num_kept = 0;
  for (int k = 0; k < self->count; ++k) {
    if (self->entries[k].transient) {
      self->entries[num_kept++] = self->entries[k];
    } else {
      ids[num_removed++] = self->entries[k].id;
      free_entry(&self->entries[k]);
    }
  }
  for (int k = num_kept; k < self->count; ++k) {
    self->entries[k] = (notify_entry_t){0};
  }
  self->count = num_kept;
  if (num_removed == 0) {
    return;
  }
  self->generation++;
  for (int k = 0; k < num_removed; ++k) {
    notify_closed(self, ids[k], NOTIFY_CLOSE_DISMISSED);
  }
}

void notify_store_mark_read(notify_store_t* self) {
  if (self == NULL) {
    return;
  }
  for (int k = 0; k < self->count; ++k) {
    notify_entry_t* entry = &self->entries[k];
    if (entry->unread && !entry->transient) {
      entry->unread = false;
      self->generation++;
    }
  }
}

int notify_store_count(const notify_store_t* self) {
  int count = 0;
  for (int k = 0; self != NULL && k < self->count; ++k) {
    count += self->entries[k].transient ? 0 : 1;
  }
  return count;
}

const notify_entry_t* notify_store_get(const notify_store_t* self, int index) {
  if (self == NULL || index < 0) {
    return NULL;
  }
  const int k = nth_newest_index(self, index, false);
  return k >= 0 ? &self->entries[k] : NULL;
}

int notify_store_unread(const notify_store_t* self) {
  int unread = 0;
  for (int k = 0; self != NULL && k < self->count; ++k) {
    unread += (self->entries[k].unread && !self->entries[k].transient) ? 1 : 0;
  }
  return unread;
}

bool notify_store_unread_critical(const notify_store_t* self) {
  for (int k = 0; self != NULL && k < self->count; ++k) {
    const notify_entry_t* entry = &self->entries[k];
    if (entry->unread && !entry->transient && entry->urgency == NOTIFY_URGENCY_CRITICAL) {
      return true;
    }
  }
  return false;
}

int notify_store_popup_count(const notify_store_t* self) {
  int count = 0;
  for (int k = 0; self != NULL && k < self->count; ++k) {
    count += self->entries[k].popup ? 1 : 0;
  }
  return count;
}

const notify_entry_t* notify_store_get_popup(const notify_store_t* self, int index) {
  if (self == NULL || index < 0) {
    return NULL;
  }
  const int k = nth_newest_index(self, index, true);
  return k >= 0 ? &self->entries[k] : NULL;
}

void notify_store_end_popup(notify_store_t* self, uint32_t id) {
  if (self == NULL) {
    return;
  }
  const int index = find_index(self, id);
  if (index >= 0) {
    end_popup_at(self, index);
  }
}

void notify_store_end_popups(notify_store_t* self) {
  if (self == NULL) {
    return;
  }
  // Iterate from the newest entry, since ending a transient popup removes its entry.
  for (int k = self->count - 1; k >= 0; --k) {
    end_popup_at(self, k);
  }
}

void notify_store_set_popups_enabled(notify_store_t* self, bool enabled) {
  if (self != NULL && self->popups_disabled == enabled) {
    self->popups_disabled = !enabled;
    self->generation++;
  }
}

void notify_store_set_do_not_disturb(notify_store_t* self, bool enabled) {
  if (self == NULL || self->do_not_disturb == enabled) {
    return;
  }
  self->do_not_disturb = enabled;
  self->generation++;
  if (enabled) {
    for (int k = self->count - 1; k >= 0; --k) {
      if (self->entries[k].urgency != NOTIFY_URGENCY_CRITICAL) {
        end_popup_at(self, k);
      }
    }
  }
}

bool notify_store_do_not_disturb(const notify_store_t* self) {
  return self != NULL && self->do_not_disturb;
}

bool notify_store_shows_popups(const notify_store_t* self, enum notify_urgency_t urgency) {
  return self != NULL && !self->popups_disabled &&
         (!self->do_not_disturb || urgency == NOTIFY_URGENCY_CRITICAL);
}

uint32_t notify_store_generation(const notify_store_t* self) {
  return self != NULL ? self->generation : 0;
}
