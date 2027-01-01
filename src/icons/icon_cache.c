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
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING
// BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
// NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
// DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
//-------------------------------------------------------------------------------------------------

#include <icons/icon_cache.h>

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <gfx/image.h>
#include <gfx/image_loader.h>
#include <icons/icon_theme.h>

#define ICON_CACHE_CAPACITY 32
#define GENERIC_ICON_NAME "application-x-executable"

typedef struct {
  char* key;
  image_t* image;
  uint64_t last_used;
  bool used;
} icon_cache_entry_t;

struct icon_cache_s {
  icon_theme_t* theme;
  int pixel_size;
  uint64_t tick;
  icon_cache_entry_t entries[ICON_CACHE_CAPACITY];
};

//-------------------------------------------------------------------------------------------------
// Private helpers.
//-------------------------------------------------------------------------------------------------

static icon_cache_entry_t* cache_find(icon_cache_t* self, const char* key) {
  for (int i = 0; i < ICON_CACHE_CAPACITY; ++i) {
    if (self->entries[i].used && strcmp(self->entries[i].key, key) == 0) {
      return &self->entries[i];
    }
  }
  return NULL;
}

static void cache_entry_clear(icon_cache_entry_t* entry) {
  free(entry->key);
  image_destroy(entry->image);
  *entry = (icon_cache_entry_t){.key = NULL, .image = NULL, .last_used = 0, .used = false};
}

static icon_cache_entry_t* cache_evict_slot(icon_cache_t* self) {
  for (int i = 0; i < ICON_CACHE_CAPACITY; ++i) {
    if (!self->entries[i].used) {
      return &self->entries[i];
    }
  }

  icon_cache_entry_t* oldest = &self->entries[0];
  for (int i = 1; i < ICON_CACHE_CAPACITY; ++i) {
    if (self->entries[i].last_used < oldest->last_used) {
      oldest = &self->entries[i];
    }
  }

  cache_entry_clear(oldest);
  return oldest;
}

// Store a key (and optionally an image) in the cache. A NULL image records a miss.
static icon_cache_entry_t* cache_insert(icon_cache_t* self, const char* key, image_t* image) {
  icon_cache_entry_t* entry = cache_find(self, key);
  if (entry != NULL) {
    // This should not happen, but never leak an image if it does.
    image_destroy(image);
    entry->last_used = ++self->tick;
    return entry;
  }

  entry = cache_evict_slot(self);

  char* key_copy = strdup(key);
  if (key_copy == NULL) {
    image_destroy(image);
    return NULL;
  }

  *entry = (icon_cache_entry_t){
      .key = key_copy,
      .image = image,
      .last_used = ++self->tick,
      .used = true,
  };
  return entry;
}

static image_t* load_icon(icon_cache_t* self, const char* icon) {
  char* path = icon_theme_find(self->theme, icon, self->pixel_size);
  if (path == NULL) {
    return NULL;
  }

  image_t* image = image_load_file(path, self->pixel_size, self->pixel_size);
  free(path);
  return image;
}

static const image_t* get_icon(icon_cache_t* self, const char* icon) {
  icon_cache_entry_t* entry = cache_find(self, icon);
  if (entry != NULL) {
    entry->last_used = ++self->tick;
    return entry->image;
  }

  image_t* image = load_icon(self, icon);
  entry = cache_insert(self, icon, image);
  return entry != NULL ? entry->image : NULL;
}

static const image_t* get_generic_icon(icon_cache_t* self) {
  icon_cache_entry_t* entry = cache_find(self, GENERIC_ICON_NAME);
  if (entry != NULL) {
    entry->last_used = ++self->tick;
    return entry->image;
  }

  image_t* image = load_icon(self, GENERIC_ICON_NAME);
  entry = cache_insert(self, GENERIC_ICON_NAME, image);
  return entry != NULL ? entry->image : NULL;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

icon_cache_t* icon_cache_create(int pixel_size, const char* themes) {
  if (pixel_size < 1) {
    return NULL;
  }

  icon_theme_t* theme = icon_theme_create(themes);
  if (theme == NULL) {
    return NULL;
  }

  icon_cache_t* self = icon_cache_create_with_theme(pixel_size, theme);
  icon_theme_unref(theme);
  return self;
}

icon_cache_t* icon_cache_create_with_theme(int pixel_size, icon_theme_t* theme) {
  if (pixel_size < 1 || theme == NULL) {
    return NULL;
  }

  icon_cache_t* self = (icon_cache_t*)calloc(1, sizeof(icon_cache_t));
  if (self == NULL) {
    return NULL;
  }

  self->pixel_size = pixel_size;
  self->theme = icon_theme_ref(theme);

  return self;
}

void icon_cache_destroy(icon_cache_t* self) {
  if (self == NULL) {
    return;
  }

  for (int i = 0; i < ICON_CACHE_CAPACITY; ++i) {
    cache_entry_clear(&self->entries[i]);
  }
  icon_theme_unref(self->theme);
  free(self);
}

int icon_cache_pixel_size(const icon_cache_t* self) {
  return self != NULL ? self->pixel_size : 0;
}

const image_t* icon_cache_get(icon_cache_t* self, const char* icon) {
  if (self == NULL) {
    return NULL;
  }

  if (icon == NULL || icon[0] == 0) {
    return get_generic_icon(self);
  }

  const image_t* image = get_icon(self, icon);
  if (image != NULL) {
    return image;
  }

  return get_generic_icon(self);
}

const image_t* icon_cache_try_get(icon_cache_t* self, const char* icon) {
  if (self == NULL || icon == NULL || icon[0] == 0) {
    return NULL;
  }

  return get_icon(self, icon);
}
