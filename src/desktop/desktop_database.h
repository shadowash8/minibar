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

#ifndef MINIBAR_DESKTOP_DATABASE_H_
#define MINIBAR_DESKTOP_DATABASE_H_

#include <desktop/desktop_entry.h>

struct desktop_database_s;
typedef struct desktop_database_s desktop_database_t;

/// @brief Create a desktop database.
/// @returns the desktop database object, or NULL if creation failed.
desktop_database_t* desktop_database_create(void);

/// @brief Destroy a desktop database.
/// @param self The desktop database object.
void desktop_database_destroy(desktop_database_t* self);

/// @brief Refresh the desktop database.
///
/// Read the current system/user installed applications and update the database.
///
/// @param self The desktop database object.
void desktop_database_refresh(desktop_database_t* self);

/// @brief Get an item from the desktop database by desktop entry ID.
/// @param self The desktop database object.
/// @param entry_id The desktop entry ID.
/// @returns the desktop entry object for the given ID, or NULL if it does not exist.
/// @note The returned entry is owned by the database. It stays valid until the next
/// desktop_database_refresh() or desktop_database_destroy() call.
desktop_entry_t* desktop_database_find(const desktop_database_t* self, const char* entry_id);

/// @brief Query desktop app entries from the database.
/// @param self The desktop database object.
/// @param query The query string. Must not be NULL.
/// @param[out] matches An array of at least @p max_matches entries that will be populated with
/// the matching database entries, best match first.
/// @param max_matches The max number of matches that the matches array can hold.
/// @returns the number of matches written to @p matches (between zero and
/// @c max_matches, and never more than the number of entries in the database), or 0 if any
/// argument is invalid.
/// @note The returned entries are owned by the database and share the lifetime documented for
/// desktop_database_get().
int desktop_database_query_apps(const desktop_database_t* self,
                                const char* query,
                                desktop_entry_t** matches,
                                int max_matches);

#endif  // MINIBAR_DESKTOP_DATABASE_H_
