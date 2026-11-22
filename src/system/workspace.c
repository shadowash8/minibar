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

#include <system/workspace.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <tllist.h>
#include <wayland-client.h>

#include <ext-workspace-v1.h>

#define LOG_MODULE "workspace"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#include "workspace_internal.h"

_Static_assert(WORKSPACE_STATE_ACTIVE ==
                   (enum workspace_state_t)EXT_WORKSPACE_HANDLE_V1_STATE_ACTIVE,
               "workspace state mismatch");
_Static_assert(WORKSPACE_STATE_URGENT ==
                   (enum workspace_state_t)EXT_WORKSPACE_HANDLE_V1_STATE_URGENT,
               "workspace state mismatch");
_Static_assert(WORKSPACE_STATE_HIDDEN ==
                   (enum workspace_state_t)EXT_WORKSPACE_HANDLE_V1_STATE_HIDDEN,
               "workspace state mismatch");

#define NO_SORT_KEY UINT64_MAX

struct workspace_group_s {
  struct ext_workspace_group_handle_v1* handle;
  tll(struct wl_output*) outputs;
};

typedef struct {
  uint32_t manager_name;
  struct ext_workspace_manager_v1* manager;
  tll(struct workspace_group_s) groups;
  tll(workspace_t) workspaces;
  uint32_t generation;
} workspace_manager_t;

static workspace_manager_t* s_instance;

//-------------------------------------------------------------------------------------------------
// Helpers.
//-------------------------------------------------------------------------------------------------

static bool group_has_output(const struct workspace_group_s* group,
                             const struct wl_output* output) {
  tll_foreach(group->outputs, it) {
    if (it->item == output) {
      return true;
    }
  }
  return false;
}

static void release_group(struct workspace_group_s* group) {
  ext_workspace_group_handle_v1_destroy(group->handle);
  tll_free(group->outputs);
}

static void release_workspace(workspace_t* workspace) {
  ext_workspace_handle_v1_destroy(workspace->handle);
}

// Release all groups and workspaces. The handles stay valid until the client destroys them, even
// when the manager is gone, so they are always destroyed here.
static void clear_all(workspace_manager_t* self) {
  tll_foreach(self->workspaces, it) {
    release_workspace(&it->item);
  }
  tll_free(self->workspaces);

  tll_foreach(self->groups, it) {
    release_group(&it->item);
  }
  tll_free(self->groups);
}

//-------------------------------------------------------------------------------------------------
// Ordering.
//-------------------------------------------------------------------------------------------------

uint64_t workspace_name_key(const char* name) {
  uint64_t key = NO_SORT_KEY;
  for (; *name != '\0'; ++name) {
    if (*name >= '0' && *name <= '9') {
      key = ((key != NO_SORT_KEY) ? key * 10U : 0U) + (uint64_t)(*name - '0');
    } else {
      key = NO_SORT_KEY;
    }
  }
  return key;
}

static uint64_t sort_key(const workspace_t* workspace) {
  return (workspace->coord_key != NO_SORT_KEY) ? workspace->coord_key : workspace->name_key;
}

size_t workspace_insert_sorted(workspace_t** items,
                               size_t count,
                               size_t max,
                               workspace_t* workspace) {
  // Insert after the items that compare equal, to keep the original (announcement) order.
  size_t pos = count;
  while (pos > 0 && sort_key(items[pos - 1]) > sort_key(workspace)) {
    --pos;
  }
  if (pos >= max) {
    return count;
  }

  // When the array is full the last item is dropped.
  if (count < max) {
    ++count;
  }
  for (size_t i = count - 1; i > pos; --i) {
    items[i] = items[i - 1];
  }
  items[pos] = workspace;
  return count;
}

//-------------------------------------------------------------------------------------------------
// Workspace event handlers.
//-------------------------------------------------------------------------------------------------

static void workspace_handle_id(void* data,
                                struct ext_workspace_handle_v1* handle,
                                const char* id) {
  (void)data;
  (void)handle;
  (void)id;
}

static void workspace_handle_name(void* data,
                                  struct ext_workspace_handle_v1* handle,
                                  const char* name) {
  (void)handle;
  ((workspace_t*)data)->name_key = workspace_name_key(name);
}

static void workspace_handle_coordinates(void* data,
                                         struct ext_workspace_handle_v1* handle,
                                         struct wl_array* coordinates) {
  (void)handle;
  workspace_t* workspace = (workspace_t*)data;

  // The first two dimensions decide the order.
  const uint32_t* values = (const uint32_t*)coordinates->data;
  const size_t num_dims = coordinates->size / sizeof(uint32_t);
  workspace->coord_key = NO_SORT_KEY;
  if (num_dims > 0) {
    workspace->coord_key = ((uint64_t)values[0] << 32) | ((num_dims > 1) ? values[1] : 0U);
  }
}

static void workspace_handle_state(void* data,
                                   struct ext_workspace_handle_v1* handle,
                                   uint32_t state) {
  (void)handle;
  ((workspace_t*)data)->state = state;
}

static void workspace_handle_capabilities(void* data,
                                          struct ext_workspace_handle_v1* handle,
                                          uint32_t capabilities) {
  // The compositor ignores requests that it does not support, so the capabilities are not needed.
  (void)data;
  (void)handle;
  (void)capabilities;
}

static void workspace_handle_removed(void* data, struct ext_workspace_handle_v1* handle) {
  (void)handle;
  workspace_manager_t* self = s_instance;

  tll_foreach(self->workspaces, it) {
    if (&it->item == data) {
      release_workspace(&it->item);
      tll_remove(self->workspaces, it);
      break;
    }
  }
}

static const struct ext_workspace_handle_v1_listener workspace_listener = {
    .id = workspace_handle_id,
    .name = workspace_handle_name,
    .coordinates = workspace_handle_coordinates,
    .state = workspace_handle_state,
    .capabilities = workspace_handle_capabilities,
    .removed = workspace_handle_removed,
};

//-------------------------------------------------------------------------------------------------
// Workspace group event handlers.
//-------------------------------------------------------------------------------------------------

static void group_handle_capabilities(void* data,
                                      struct ext_workspace_group_handle_v1* handle,
                                      uint32_t capabilities) {
  (void)data;
  (void)handle;
  (void)capabilities;
}

static void group_handle_output_enter(void* data,
                                      struct ext_workspace_group_handle_v1* handle,
                                      struct wl_output* output) {
  (void)handle;
  struct workspace_group_s* group = (struct workspace_group_s*)data;

  if (!group_has_output(group, output)) {
    tll_push_back(group->outputs, output);
  }
}

static void group_handle_output_leave(void* data,
                                      struct ext_workspace_group_handle_v1* handle,
                                      struct wl_output* output) {
  (void)handle;
  struct workspace_group_s* group = (struct workspace_group_s*)data;

  tll_foreach(group->outputs, it) {
    if (it->item == output) {
      tll_remove(group->outputs, it);
      break;
    }
  }
}

static void group_handle_workspace_enter(void* data,
                                         struct ext_workspace_group_handle_v1* handle,
                                         struct ext_workspace_handle_v1* workspace_handle) {
  (void)handle;
  if (workspace_handle != NULL) {
    workspace_t* workspace = ext_workspace_handle_v1_get_user_data(workspace_handle);
    workspace->group = (struct workspace_group_s*)data;
  }
}

static void group_handle_workspace_leave(void* data,
                                         struct ext_workspace_group_handle_v1* handle,
                                         struct ext_workspace_handle_v1* workspace_handle) {
  (void)handle;
  if (workspace_handle != NULL) {
    workspace_t* workspace = ext_workspace_handle_v1_get_user_data(workspace_handle);
    if (workspace->group == (struct workspace_group_s*)data) {
      workspace->group = NULL;
    }
  }
}

static void group_handle_removed(void* data, struct ext_workspace_group_handle_v1* handle) {
  (void)handle;
  workspace_manager_t* self = s_instance;

  tll_foreach(self->workspaces, it) {
    if (it->item.group == data) {
      it->item.group = NULL;
    }
  }

  tll_foreach(self->groups, it) {
    if (&it->item == data) {
      release_group(&it->item);
      tll_remove(self->groups, it);
      break;
    }
  }
}

static const struct ext_workspace_group_handle_v1_listener group_listener = {
    .capabilities = group_handle_capabilities,
    .output_enter = group_handle_output_enter,
    .output_leave = group_handle_output_leave,
    .workspace_enter = group_handle_workspace_enter,
    .workspace_leave = group_handle_workspace_leave,
    .removed = group_handle_removed,
};

//-------------------------------------------------------------------------------------------------
// Workspace manager event handlers.
//-------------------------------------------------------------------------------------------------

static void manager_handle_workspace_group(void* data,
                                           struct ext_workspace_manager_v1* manager,
                                           struct ext_workspace_group_handle_v1* handle) {
  (void)manager;
  workspace_manager_t* self = (workspace_manager_t*)data;

  tll_push_back(self->groups, ((struct workspace_group_s){.handle = handle}));
  ext_workspace_group_handle_v1_add_listener(handle, &group_listener, &tll_back(self->groups));
}

static void manager_handle_workspace(void* data,
                                     struct ext_workspace_manager_v1* manager,
                                     struct ext_workspace_handle_v1* handle) {
  (void)manager;
  workspace_manager_t* self = (workspace_manager_t*)data;

  tll_push_back(self->workspaces,
                ((workspace_t){
                    .handle = handle,
                    .coord_key = NO_SORT_KEY,
                    .name_key = NO_SORT_KEY,
                }));
  ext_workspace_handle_v1_add_listener(handle, &workspace_listener, &tll_back(self->workspaces));
}

static void manager_handle_done(void* data, struct ext_workspace_manager_v1* manager) {
  (void)manager;
  workspace_manager_t* self = (workspace_manager_t*)data;
  ++self->generation;
}

// Forget the workspace manager and everything that it announced.
static void drop_manager(workspace_manager_t* self) {
  clear_all(self);
  ext_workspace_manager_v1_destroy(self->manager);
  self->manager = NULL;
  self->manager_name = 0;
  ++self->generation;
}

static void manager_handle_finished(void* data, struct ext_workspace_manager_v1* manager) {
  (void)manager;
  drop_manager((workspace_manager_t*)data);
}

static const struct ext_workspace_manager_v1_listener manager_listener = {
    .workspace_group = manager_handle_workspace_group,
    .workspace = manager_handle_workspace,
    .done = manager_handle_done,
    .finished = manager_handle_finished,
};

//-------------------------------------------------------------------------------------------------
// Registry.
//-------------------------------------------------------------------------------------------------

void workspace_handle_global(struct wl_registry* registry,
                             uint32_t name,
                             const char* interface,
                             uint32_t version) {
  (void)version;
  workspace_manager_t* self = s_instance;

  if (self == NULL || self->manager != NULL ||
      strcmp(interface, ext_workspace_manager_v1_interface.name) != 0) {
    return;
  }

  self->manager = wl_registry_bind(registry, name, &ext_workspace_manager_v1_interface, 1);
  self->manager_name = name;
  ext_workspace_manager_v1_add_listener(self->manager, &manager_listener, self);

  LOG_INFO("workspace manager bound");
}

void workspace_handle_global_remove(uint32_t name) {
  workspace_manager_t* self = s_instance;

  if (self == NULL || self->manager == NULL || name != self->manager_name) {
    return;
  }
  drop_manager(self);
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

void workspace_init(void) {
  if (s_instance != NULL) {
    return;
  }

  s_instance = calloc(1, sizeof(*s_instance));
  if (s_instance == NULL) {
    LOG_WARN("out of memory");
  }
}

void workspace_destroy(void) {
  workspace_manager_t* self = s_instance;
  if (self == NULL) {
    return;
  }
  s_instance = NULL;

  // Destroy the handles first, then stop the manager (the stop request must be the last one).
  clear_all(self);
  if (self->manager != NULL) {
    ext_workspace_manager_v1_stop(self->manager);
    ext_workspace_manager_v1_destroy(self->manager);
  }

  free(self);
}

uint32_t workspace_generation(void) {
  return (s_instance != NULL) ? s_instance->generation : 0;
}

static struct workspace_group_s* group_for_output(workspace_manager_t* self,
                                                  struct wl_output* output) {
  if (tll_length(self->groups) == 0) {
    return NULL;
  }

  tll_foreach(self->groups, it) {
    if (group_has_output(&it->item, output)) {
      return &it->item;
    }
  }

  // Fall back to the first group (e.g. when the compositor uses a single group for all outputs).
  return &tll_front(self->groups);
}

// Get the visible workspaces of the group that contains an output, in display order.
static size_t collect_workspaces(struct wl_output* output, workspace_t** items) {
  workspace_manager_t* self = s_instance;
  if (self == NULL) {
    return 0;
  }

  const struct workspace_group_s* group = group_for_output(self, output);
  if (group == NULL) {
    return 0;
  }

  size_t count = 0;
  tll_foreach(self->workspaces, it) {
    workspace_t* workspace = &it->item;
    if (workspace->group == group && (workspace->state & WORKSPACE_STATE_HIDDEN) == 0) {
      count = workspace_insert_sorted(items, count, WORKSPACE_MAX, workspace);
    }
  }
  return count;
}

size_t workspace_get_states(struct wl_output* output, uint8_t* states) {
  workspace_t* items[WORKSPACE_MAX];
  const size_t count = collect_workspaces(output, items);
  for (size_t i = 0; i < count; ++i) {
    states[i] = (uint8_t)items[i]->state;
  }
  return count;
}

void workspace_activate(struct wl_output* output, size_t index) {
  workspace_t* items[WORKSPACE_MAX];
  if (index < collect_workspaces(output, items)) {
    ext_workspace_handle_v1_activate(items[index]->handle);
    ext_workspace_manager_v1_commit(s_instance->manager);
  }
}
