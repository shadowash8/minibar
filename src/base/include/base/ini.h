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

#ifndef MINIBAR_INI_H_
#define MINIBAR_INI_H_

#include <stdbool.h>

struct ini_s;
typedef struct ini_s ini_t;

/// @brief Opens an INI file and initializes the internal state.
/// @param filename The path to the INI file.
/// @return a pointer to the initialized object, or NULL on failure.
ini_t* ini_open(const char* filename);

/// @brief Performs cleanup to free resources associated with an opened INI object.
///
/// This function must be called when the INI object is no longer needed to prevent memory leaks.
///
/// @param self The INI object to close and free.
void ini_close(ini_t* self);

/// @brief Reads the next line from the INI file.
/// @param self Pointer to the INI object.
/// @return true if a line was successfully read, false otherwise (EOF or error).
bool ini_next(ini_t* self);

/// @brief Checks if the current line parsed by ini_next is a valid key/value pair.
/// @param self Pointer to the INI object.
/// @return true if a valid key was found.
bool ini_has_key_value(const ini_t* self);

/// @brief Checks if the current line parsed by ini_next matches the given key.
/// @param self Pointer to the INI object.
/// @param key Full key name on the form "section.key".
/// @return true if the current element matches the given key.
bool ini_is_key(const ini_t* self, const char* key);

/// @brief Retrieves the key name from the currently parsed INI element.
/// @param self Pointer to the INI object.
/// @return a pointer to the stored key string, or NULL on failure.
const char* ini_get_key(const ini_t* self);

/// @brief Retrieves the raw string value from the currently parsed INI element.
///
/// This function returns the value as a string pointer. The returned pointer is owned by the INI
/// object and must not be freed.
///
/// @param self Pointer to the INI object.
/// @return a pointer to the stored value string, or NULL on failure.
const char* ini_as_str(const ini_t* self);

/// @brief Converts the raw string value to an integer.
/// @param self Pointer to the INI object.
/// @return the integer value, or 0 on failure.
int ini_as_int(const ini_t* self);

/// @brief Converts the raw string value to a double-precision floating-point number.
/// @param self Pointer to the INI object.
/// @return the double value, or 0.0 on failure.
double ini_as_double(const ini_t* self);

/// @brief Converts the raw string value to a boolean.
/// @param self Pointer to the INI object.
/// @return true if the lower case representation of the string value is "true", "yes", "on" or "1".
bool ini_as_bool(const ini_t* self);

/// @brief Converts the raw string value to an integer, strictly.
///
/// Unlike ini_as_int(), the whole value must be an integer number (e.g. "32px" is rejected).
/// Numbers outside of the range of an int are saturated.
///
/// @param self Pointer to the INI object.
/// @param[out] value The integer value. Left untouched on failure.
/// @return true if the value is an integer number.
bool ini_try_int(const ini_t* self, int* value);

/// @brief Converts the raw string value to a boolean, strictly.
/// @param self Pointer to the INI object.
/// @param[out] value true for "true", "yes", "on" or "1", and false for "false", "no", "off" or
/// "0" (case insensitive). Left untouched on failure.
/// @return true if the value is one of the recognized boolean names.
bool ini_try_bool(const ini_t* self, bool* value);

/// @brief Get the line number of the currently parsed INI element.
/// @param self Pointer to the INI object.
/// @return the one-based number of the last line that was read, e.g. for diagnostics.
int ini_line(const ini_t* self);

#endif  // MINIBAR_INI_H_
