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

#ifndef MINIBAR_LAUNCH_HISTORY_H_
#define MINIBAR_LAUNCH_HISTORY_H_

/// @brief Maximum number of items that are kept in the launch history.
#define LAUNCH_HISTORY_MAX_ITEMS 64

/// @brief Opaque type for a loaded launch history.
///
/// The launch history keeps a score per desktop file ID that reflects how frequently and how
/// recently an application has been launched. It is persisted as a small text file:
///
///     minibar-launch-history/<version>
///     <desktop-id>,<score>
///     ...
///
/// Items are stored best first. A file with a missing or older manifest is treated as empty and is
/// overwritten on the next update, while a file from a newer version is never written.
typedef struct launch_history_s launch_history_t;

/// @brief Get the default path of the launch history file.
///
/// The path is $XDG_STATE_HOME/minibar/launch_history, where $XDG_STATE_HOME defaults to
/// $HOME/.local/state.
///
/// @returns a newly allocated path that the caller must free, or NULL if neither XDG_STATE_HOME nor
/// HOME is set.
char* launch_history_default_path(void);

/// @brief Load the launch history from file.
/// @param path The path of the launch history file (may be NULL).
/// @returns the loaded launch history, which is empty if the file is missing, invalid or from
/// another version, or NULL on allocation failure. Free it with launch_history_destroy().
launch_history_t* launch_history_load(const char* path);

/// @brief Destroy a launch history.
/// @param self The launch history (may be NULL).
void launch_history_destroy(launch_history_t* self);

/// @brief Get the number of items in the launch history.
/// @param self The launch history (may be NULL).
/// @returns the number of items.
int launch_history_count(const launch_history_t* self);

/// @brief Get the desktop file ID of a launch history item.
/// @param self The launch history.
/// @param index The item index, where index 0 is the best ranked item.
/// @returns the desktop file ID (owned by @p self), or NULL if @p index is out of range.
const char* launch_history_id(const launch_history_t* self, int index);

/// @brief Record that an application was launched.
///
/// Reads the current launch history file, updates the scores and atomically replaces the file
/// with the result. The containing directory is created if necessary. Any failure is silently
/// ignored, and a file from a newer version is left untouched.
///
/// @param path The path of the launch history file (may be NULL).
/// @param id The desktop file ID of the launched application (may be NULL).
void launch_history_record(const char* path, const char* id);

#endif  // MINIBAR_LAUNCH_HISTORY_H_
