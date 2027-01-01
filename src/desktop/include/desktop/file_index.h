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

#ifndef MINIBAR_DESKTOP_FILE_INDEX_H_
#define MINIBAR_DESKTOP_FILE_INDEX_H_

#include <stdbool.h>

/// @brief Opaque type for an indexed tree of user files (excluding hidden files and directories).
typedef struct file_index_s file_index_t;

/// @brief Callback invoked on the main thread when a background file scan completes.
/// @param user_data Opaque pointer passed to file_index_set_callback().
typedef void (*file_index_callback_t)(void* user_data);

/// @brief Acquire a reference to the shared home-directory file index singleton.
///
/// The index starts empty and is populated asynchronously via file_index_ensure_fresh() or
/// file_index_refresh(). Release the reference with file_index_release().
/// @returns the shared file index, or NULL on failure.
file_index_t* file_index_acquire(void);

/// @brief Release a reference acquired from file_index_acquire().
/// @param self The shared file index (may be NULL).
void file_index_release(file_index_t* self);

/// @brief Create a standalone file index rooted at @p root_dir (for testing or custom roots).
/// @param root_dir Root directory to scan, or NULL to use `$HOME`.
/// @returns a new file index, or NULL on failure. Destroy with file_index_destroy().
file_index_t* file_index_create(const char* root_dir);

/// @brief Destroy a standalone file index created with file_index_create().
/// @param self The file index (may be NULL).
void file_index_destroy(file_index_t* self);

/// @brief Set or clear the callback invoked when an asynchronous scan finishes.
/// @param self The file index (may be NULL).
/// @param cb The callback function, or NULL to clear.
/// @param user_data Opaque user data passed to @p cb.
void file_index_set_callback(file_index_t* self, file_index_callback_t cb, void* user_data);

/// @brief Trigger an asynchronous background scan if the index has not been scanned recently.
///
/// Uses a background job (base/job.h) and never blocks the calling thread. No-op if a scan is
/// already running or the refresh throttle interval has not elapsed.
/// @param self The file index (may be NULL).
void file_index_ensure_fresh(file_index_t* self);

/// @brief Trigger an asynchronous background scan immediately (unless one is already running).
/// @param self The file index (may be NULL).
void file_index_refresh(file_index_t* self);

/// @brief Scan the root directory synchronously in the calling thread.
/// @param self The file index (may be NULL).
void file_index_refresh_sync(file_index_t* self);

/// @brief Check whether a background scan is currently running.
/// @param self The file index (may be NULL).
/// @returns true if a scan job is in flight.
bool file_index_is_scanning(const file_index_t* self);

/// @brief Check whether at least one scan snapshot has completed.
/// @param self The file index (may be NULL).
/// @returns true if a snapshot has been populated (even if zero files were found).
bool file_index_has_snapshot(const file_index_t* self);

/// @brief Get the number of indexed files in the current snapshot.
/// @param self The file index (may be NULL).
/// @returns the number of files.
int file_index_count(const file_index_t* self);

/// @brief Get the relative path (from the root directory) of an indexed file.
/// @param self The file index.
/// @param index File index in `0 .. file_index_count(self) - 1`.
/// @returns a borrowed NUL-terminated relative path, or NULL if out of range.
/// @note The pointer stays valid until the next snapshot swap (scan completion) or destruction.
const char* file_index_rel_path(const file_index_t* self, int index);

/// @brief Allocate and return the full filesystem path of an indexed file.
/// @param self The file index.
/// @param index File index in `0 .. file_index_count(self) - 1`.
/// @returns a newly allocated path that the caller must free(), or NULL if out of range.
char* file_index_full_path(const file_index_t* self, int index);

/// @brief Fuzzy search indexed files by relative path.
///
/// Query tokens (whitespace-separated) must all fuzzy-match the path (AND semantics). Filename
/// matches, contiguous runs, and word/path boundaries are ranked highest. An empty or
/// whitespace-only query returns entries in snapshot order (shallowest first, then alphabetical).
/// @param self The file index.
/// @param query Search query string. Must not be NULL.
/// @param[out] matches Array of at least @p max_matches integers receiving matching file indices.
/// @param max_matches Maximum number of indices to write into @p matches.
/// @returns the number of matching indices written to @p matches.
int file_index_query(const file_index_t* self, const char* query, int* matches, int max_matches);

#endif  // MINIBAR_DESKTOP_FILE_INDEX_H_
