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

#ifndef MINIBAR_HASH_UTILS_H_
#define MINIBAR_HASH_UTILS_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/// @brief Calculate the 64-bit hash of a string.
/// @param str The string.
/// @returns the FNV-1a 64-bit hash of the string.
static inline uint64_t hash_fnv1a64(const char* str) {
  uint64_t hash = UINT64_C(14695981039346656037);
  while (*str) {
    hash ^= (unsigned char)*str++;
    hash *= UINT64_C(1099511628211);
  }
  return hash;
}

/// @brief Mix the bits of a 64-bit value (SplitMix64 finalizer).
/// @param z The value to mix.
/// @returns the mixed value.
static inline uint64_t hash_mix64(uint64_t z) {
  z = (z ^ (z >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
  z = (z ^ (z >> 27)) * UINT64_C(0x94d049bb133111eb);
  return z ^ (z >> 31);
}

/// @brief Combine a hash with another 64-bit value (e.g. another hash).
/// @param h The hash to combine into.
/// @param x The value (or hash) to combine with @p h.
/// @returns the combined hash.
static inline uint64_t hash_combine64(uint64_t h, uint64_t x) {
  const uint64_t C = UINT64_C(0x9e3779b97f4a7c15);
  return hash_mix64(h ^ hash_mix64(x + C));
}

/// @brief Combine a hash with a signed integer (e.g. an int, an enum or a bucket index).
/// @param h The hash to combine into.
/// @param x The integer value.
/// @returns the combined hash.
static inline uint64_t hash_combine_int(uint64_t h, int64_t x) {
  return hash_combine64(h, (uint64_t)x);
}

/// @brief Combine a hash with a boolean.
/// @param h The hash to combine into.
/// @param b The boolean value.
/// @returns the combined hash.
static inline uint64_t hash_combine_bool(uint64_t h, bool b) {
  return hash_combine64(h, b ? 1U : 0U);
}

/// @brief Combine a hash with a string (NULL-safe).
/// @param h The hash to combine into.
/// @param str The string, or NULL.
/// @returns the combined hash.
static inline uint64_t hash_combine_str(uint64_t h, const char* str) {
  return hash_combine64(h, str != NULL ? hash_fnv1a64(str) : 0U);
}

#endif  // MINIBAR_HASH_UTILS_H_
