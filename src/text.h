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

#ifndef MINIBAR_TEXT_H_
#define MINIBAR_TEXT_H_

#include <stdint.h>

#include "image.h"

typedef struct text_t text_t;

enum text_anchor { TEXT_ANCHOR_LEFT, TEXT_ANCHOR_RIGHT, TEXT_ANCHOR_CENTER };

text_t* text_create(const char* font_name, int font_size);

void text_destroy(text_t* txt);

void text_draw_string(text_t* txt,
                      image_t* img,
                      const char* str,
                      int x,
                      int y,
                      uint32_t color,
                      enum text_anchor anchor,
                      int* left,
                      int* right);

int text_font_size(text_t* txt);

#endif  // MINIBAR_TEXT_H_
