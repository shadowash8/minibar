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

#ifndef MINIBAR_WORKSPACE_INTERNAL_H_
#define MINIBAR_WORKSPACE_INTERNAL_H_

#include <system/workspace.h>

#include <stddef.h>
#include <stdint.h>

struct ext_workspace_handle_v1;
struct workspace_group_s;

/// @brief A workspace that was announced by the compositor.
typedef struct {
  struct ext_workspace_handle_v1* handle;  ///< The workspace handle.
  struct workspace_group_s* group;         ///< The group of the workspace (may be NULL).
  uint64_t coord_key;                      ///< Sort key from the coordinates (UINT64_MAX if none).
  uint64_t name_key;                       ///< Sort key from the name (UINT64_MAX if none).
  uint32_t state;                          ///< State flags (see enum workspace_state_t).
} workspace_t;

/// @brief Get the sort key of a workspace name, which is the number that the name ends with.
/// @param name The workspace name (e.g. "Workspace 3").
/// @returns the trailing number, or UINT64_MAX if the name does not end with a number.
uint64_t workspace_name_key(const char* name);

/// @brief Insert a workspace into an array that is sorted in display order.
///
/// The workspaces are ordered by coordinates when the compositor provides them, otherwise by the
/// name key. Workspaces that compare equal keep the order in which they were inserted. When the
/// array is full, the workspace that sorts last is dropped.
///
/// @param items The sorted array (room for @p max items).
/// @param count The current number of items in the array.
/// @param max The maximum number of items in the array.
/// @param workspace The workspace to insert.
/// @returns the new number of items in the array.
size_t workspace_insert_sorted(workspace_t** items,
                               size_t count,
                               size_t max,
                               workspace_t* workspace);

#endif  // MINIBAR_WORKSPACE_INTERNAL_H_
