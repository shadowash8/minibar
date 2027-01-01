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

#ifndef MINIBAR_DESKTOP_ENTRY_H_
#define MINIBAR_DESKTOP_ENTRY_H_

#include <stdbool.h>
#include <stddef.h>

/// @brief A loaded .desktop file.
/// @note All strings are owned by the struct and NULL when the key was absent.
/// @note The Name, GenericName, Comment and Keywords fields contain the best localized value for
/// the current locale (LC_MESSAGES), falling back to the unlocalized value when no localized
/// variant exists.
/// @brief How the application of a desktop entry is packaged.
enum desktop_entry_source_t {
  DESKTOP_ENTRY_SOURCE_NATIVE,   ///< Regular (distribution or user) installation.
  DESKTOP_ENTRY_SOURCE_FLATPAK,  ///< Flatpak application ("X-Flatpak" key).
  DESKTOP_ENTRY_SOURCE_SNAP,     ///< Snap application ("X-SnapInstanceName" key).
};

typedef struct desktop_entry_s {
  char* id;  ///< Desktop file ID (set by the desktop database, NULL for entries loaded directly).
  char* name;
  char* generic_name;
  char* comment;
  char* exec;
  char* icon;
  char* try_exec;
  char* path;           ///< Working directory to run the program in ("Path" key).
  char* keywords;       // Raw semicolon-separated list.
  char* only_show_in;   // Raw semicolon-separated list.
  char* not_show_in;    // Raw semicolon-separated list.
  bool is_application;  ///< True if Type=Application.
  bool hidden;
  bool nodisplay;
  enum desktop_entry_source_t source;  ///< How the application is packaged.
} desktop_entry_t;

/// @brief Load a desktop entry from file.
///
/// Reads one .desktop file into a new desktop_entry_t. Keys outside of a [Desktop Entry] group
/// and keys that are not listed above are ignored. An entry whose file contains no recognized
/// keys is still returned (all of its string fields are then NULL).
///
/// @param path Path to the .desktop file. Must not be NULL.
/// @returns a newly created desktop entry object that the caller must destroy with
/// desktop_entry_destroy(), or NULL if @p path is NULL, does not refer to a regular file, or the
/// file cannot be read.
desktop_entry_t* load_desktop_file(const char* path);

/// @brief Destroy a desktop entry.
/// @param self The desktop entry object.
void desktop_entry_destroy(desktop_entry_t* self);

/// @brief Build an executable command line from a desktop entry's Exec field.
///
/// Removes desktop-entry field codes (e.g. %U, %f, %%) and trims trailing whitespace.
/// @param self The desktop entry object (may be NULL).
/// @returns a newly allocated command string that the caller must free, or NULL if the entry has
/// no Exec field or on allocation failure.
char* desktop_entry_build_exec(const desktop_entry_t* self);

/// @brief Get the name of the command that a desktop entry runs.
///
/// This is the file name (without directories) of the program in the Exec field, e.g. "firefox"
/// for "/usr/bin/firefox %u". A leading "env" with its options and variable assignments is
/// skipped (options that take a separate argument are not recognized), and for programs that are
/// run with "flatpak run" the name is taken from the
/// "--command=" argument.
/// @param self The desktop entry object (may be NULL).
/// @param[out] buffer Receives the zero terminated command name (empty on failure).
/// @param size Size of @p buffer in bytes. Longer names are truncated.
/// @returns true if a command name was found.
bool desktop_entry_command_name(const desktop_entry_t* self, char* buffer, size_t size);

/// @brief Get the display name of a desktop entry.
///
/// Returns @c self->name if it is non-empty; otherwise extracts the command name into @p buffer
/// with desktop_entry_command_name(), or returns "?" if neither is available.
/// @param self The desktop entry object (may be NULL).
/// @param[out] buffer Scratch buffer used when falling back to the command name.
/// @param size Size of @p buffer in bytes.
/// @returns a pointer to the display name (either @c self->name, @p buffer, or "?").
const char* desktop_entry_display_name(const desktop_entry_t* self, char* buffer, size_t size);

/// @brief Remove desktop-entry field codes from an Exec string.
/// @param exec The raw Exec string (may be NULL).
/// @returns a newly allocated string that the caller must free, or NULL on allocation failure or
/// if @p exec is NULL.
char* desktop_entry_strip_field_codes(const char* exec);

/// @brief Check if a desktop entry is an executable application.
/// @param self The desktop entry object.
/// @returns true if the desktop entry represent an executable application that isn't hidden.
bool desktop_entry_is_application(const desktop_entry_t* self);

#endif  // MINIBAR_DESKTOP_ENTRY_H_
