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

#ifndef MINIBAR_WORKSPACE_H_
#define MINIBAR_WORKSPACE_H_

#include <stddef.h>
#include <stdint.h>

struct wl_output;
struct wl_registry;

/// @brief The maximum number of workspaces that are reported for an output.
#define WORKSPACE_MAX 8

/// @brief Workspace state flags.
enum workspace_state_t {
  WORKSPACE_STATE_ACTIVE = 1,  ///< The workspace is active.
  WORKSPACE_STATE_URGENT = 2,  ///< The workspace requests attention.
  WORKSPACE_STATE_HIDDEN = 4,  ///< The workspace is hidden and shall not be displayed.
};

/// @brief Initialize the workspace monitor.
///
/// Binds the compositor's `ext-workspace-v1` global (if available) and starts tracking workspace
/// groups and workspaces. The monitor shares the Wayland connection of the application, so its
/// events are delivered by the main loop without any extra file descriptors or polling.
///
/// This must be called before the initial registry roundtrip, so that the workspace manager global
/// is bound in the same roundtrip as the other globals.
///
void workspace_init(void);

/// @brief Destroy the workspace monitor and release all resources.
///
/// Must be called before the Wayland display is disconnected.
void workspace_destroy(void);

/// @brief Get the current workspace generation.
///
/// The generation is incremented whenever the set of workspaces or their state changes. A widget
/// can use it to avoid rebuilding its cached snapshot on every frame.
///
/// @returns the current generation (0 if the monitor is not initialized or the compositor does not
/// support workspaces).
uint32_t workspace_generation(void);

/// @brief Handle a Wayland registry global event for the workspace manager.
///
/// The application is expected to dispatch registry global events to this handler while polling the
/// registry, since only one registry listener can be registered per registry proxy.
///
/// @param registry The Wayland registry.
/// @param name The global object name.
/// @param interface The interface name of the global object.
/// @param version The interface version of the global object.
void workspace_handle_global(struct wl_registry* registry,
                             uint32_t name,
                             const char* interface,
                             uint32_t version);

/// @brief Handle a Wayland registry global removal event.
///
/// @param name The global object name that was removed.
void workspace_handle_global_remove(uint32_t name);

/// @brief Get the states of the workspaces of the group that contains an output.
///
/// The workspaces are ordered by coordinates when the compositor provides them, otherwise by a
/// trailing number in the name (e.g. "Workspace 3"), and finally by the order in which they were
/// announced. Hidden workspaces are omitted. At most WORKSPACE_MAX workspaces are reported (the
/// first ones in that order).
///
/// If no group contains @p output (or if it is NULL), the first workspace group is used.
///
/// @param output The output to look up (may be NULL).
/// @param states Where to store the state flags of each workspace (see enum workspace_state_t).
/// There must be room for WORKSPACE_MAX entries.
/// @returns the number of workspaces.
size_t workspace_get_states(struct wl_output* output, uint8_t* states);

/// @brief Activate a workspace of the group that contains an output.
///
/// The activation is a request to the compositor, which may ignore it (see the ext-workspace-v1
/// protocol). The workspace state is updated by the compositor through the workspace events.
///
/// @param output The output to look up (may be NULL).
/// @param index The index of the workspace, in the order given by workspace_get_states(). An
/// index that is out of range is ignored.
void workspace_activate(struct wl_output* output, size_t index);

#endif  // MINIBAR_WORKSPACE_H_
