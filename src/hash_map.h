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

#ifndef MINIBAR_HASH_MAP_H_
#define MINIBAR_HASH_MAP_H_

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/// @brief Calculate the 64-bit hash of a string.
/// @param str The string.
/// @returns the FNV-1a 64-bit hash of the string.
static inline uint64_t hash_map_fnv1a64(const char* str) {
  uint64_t hash = UINT64_C(14695981039346656037);
  while (*str) {
    hash ^= (unsigned char)*str++;
    hash *= UINT64_C(1099511628211);
  }
  return hash;
}

/// @brief The result of inserting a key-value pair into a @ref hash_map_t.
typedef enum hash_map_insert_result_e {
  HASH_MAP_INSERTED,       ///< The key was inserted; the map now owns the key.
  HASH_MAP_DUPLICATE,      ///< The key already exists; the caller keeps ownership of the key.
  HASH_MAP_OUT_OF_MEMORY,  ///< The key could not be stored; the caller keeps ownership of the key.
  HASH_MAP_INVALID_ARGUMENT,  ///< The map or the key was NULL; nothing was stored.
} hash_map_insert_result_t;

/// @brief A slot in the hash map's open-addressed slot array.
typedef struct hash_map_slot_s {
  char* key;      ///< Owned by the map; NULL marks an empty slot.
  void* value;    ///< Borrowed pointer owned by the caller.
  uint64_t hash;  ///< Cached hash of |key|.
} hash_map_slot_t;

/// @brief A dynamically sized map from string keys to caller-owned pointers.
///
/// Keys are stored in a power-of-two slot array and collisions are resolved by linear probing.
/// The map owns every key inserted into it; @ref hash_map_destroy frees them all. Values are
/// never freed by the map (the caller retains ownership).
typedef struct hash_map_s {
  hash_map_slot_t* slots;  ///< Slot array, or NULL before the first insert.
  int capacity;            ///< Number of slots; a power of two, or zero before the first insert.
  int count;               ///< Number of stored keys.
} hash_map_t;

/// @brief Create a hash map.
/// @returns the hash map object, or NULL if it could not be created.
static inline hash_map_t* hash_map_create(void) {
  hash_map_t* self = (hash_map_t*)malloc(sizeof(hash_map_t));
  if (self == NULL) {
    return NULL;
  }
  *self = (hash_map_t){
      .slots = NULL,
      .capacity = 0,
      .count = 0,
  };
  return self;
}

/// @brief Destroy the hash map and free every key it owns.
/// @param self The hash map.
static inline void hash_map_destroy(hash_map_t* self) {
  if (self == NULL) {
    return;
  }
  for (int i = 0; i < self->capacity; ++i) {
    free(self->slots[i].key);
  }
  free(self->slots);
  free(self);
}

/// @brief Clear the hash map.
/// @param self The hash map.
static inline void hash_map_clear(hash_map_t* self) {
  if (self == NULL) {
    return;
  }
  for (int i = 0; i < self->capacity; ++i) {
    free(self->slots[i].key);
  }
  free(self->slots);
  *self = (hash_map_t){
      .slots = NULL,
      .capacity = 0,
      .count = 0,
  };
}

/// @brief Look up the value for a key.
/// @param self The hash map.
/// @param key The key to look for.
/// @returns A borrowed pointer owned by the caller, or NULL if the key is not found or its stored
/// value is NULL.
/// @note Because a missing key and a stored NULL value are indistinguishable here, callers that
/// use hash_map_get() as a presence test must only store non-NULL values.
static inline void* hash_map_get(const hash_map_t* self, const char* key) {
  if (self == NULL || key == NULL || self->capacity == 0) {
    return NULL;
  }

  const uint64_t hash = hash_map_fnv1a64(key);
  int index = (int)(hash & (uint64_t)(self->capacity - 1));
  while (self->slots[index].key != NULL) {
    if (self->slots[index].hash == hash && strcmp(self->slots[index].key, key) == 0) {
      return self->slots[index].value;
    }
    index = (index + 1) & (self->capacity - 1);
  }
  return NULL;
}

// Grows the slot array to keep the load factor at or below 3/4, and rehashes every stored entry.
static inline bool hash_map_grow(hash_map_t* self) {
  const int DEFAULT_CAPACITY = 64;
  const int new_capacity = (self->capacity > 0) ? (self->capacity * 2) : DEFAULT_CAPACITY;

  hash_map_slot_t* new_slots =
      (hash_map_slot_t*)malloc((size_t)new_capacity * sizeof(hash_map_slot_t));
  if (new_slots == NULL) {
    return false;
  }
  for (int i = 0; i < new_capacity; ++i) {
    new_slots[i] = (hash_map_slot_t){
        .key = NULL,
        .value = NULL,
        .hash = 0,
    };
  }

  // Reinsert every live entry; the stored hash makes this hash-free.
  for (int i = 0; i < self->capacity; ++i) {
    if (self->slots[i].key == NULL) {
      continue;
    }
    int index = (int)(self->slots[i].hash & (uint64_t)(new_capacity - 1));
    while (new_slots[index].key != NULL) {
      index = (index + 1) & (new_capacity - 1);
    }
    new_slots[index] = self->slots[i];
  }

  free(self->slots);
  self->slots = new_slots;
  self->capacity = new_capacity;
  return true;
}

/// @brief Insert a key-value pair into the hash map if the key does not already exist.
///
/// Ownership of |key| only transfers to the map when the result is @ref HASH_MAP_INSERTED; in
/// every other case the caller keeps (and must eventually free) |key|. The |value| pointer is
/// always owned by the caller and is never freed by the map.
///
/// @param self The hash map.
/// @param key A malloc'd key string to insert; must not be NULL or modified while the map owns it.
/// @param value A caller-owned pointer to associate with the key.
/// @returns @ref HASH_MAP_INSERTED if inserted, @ref HASH_MAP_DUPLICATE if the key exists,
///          @ref HASH_MAP_OUT_OF_MEMORY if storage failed, or
///          @ref HASH_MAP_INVALID_ARGUMENT if @p self or @p key is NULL.
static inline hash_map_insert_result_t hash_map_insert(hash_map_t* self, char* key, void* value) {
  if (self == NULL || key == NULL) {
    return HASH_MAP_INVALID_ARGUMENT;
  }

  const uint64_t hash = hash_map_fnv1a64(key);
  if (self->capacity > 0) {
    int index = (int)(hash & (uint64_t)(self->capacity - 1));
    while (self->slots[index].key != NULL) {
      if (self->slots[index].hash == hash && strcmp(self->slots[index].key, key) == 0) {
        return HASH_MAP_DUPLICATE;
      }
      index = (index + 1) & (self->capacity - 1);
    }
  }

  if (self->capacity == 0 || (self->count + 1) * 4 >= self->capacity * 3) {
    if (!hash_map_grow(self)) {
      return HASH_MAP_OUT_OF_MEMORY;
    }
  }

  int index = (int)(hash & (uint64_t)(self->capacity - 1));
  while (self->slots[index].key != NULL) {
    if (self->slots[index].hash == hash && strcmp(self->slots[index].key, key) == 0) {
      return HASH_MAP_DUPLICATE;
    }
    index = (index + 1) & (self->capacity - 1);
  }

  self->slots[index].key = key;
  self->slots[index].value = value;
  self->slots[index].hash = hash;
  ++self->count;
  return HASH_MAP_INSERTED;
}

#endif  // MINIBAR_HASH_MAP_H_
