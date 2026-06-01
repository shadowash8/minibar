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

#ifndef MINIBAR_BAR_H_
#define MINIBAR_BAR_H_

#include <stdbool.h>

#include "config.h"
#include "image.h"

struct bar_s;
typedef struct bar_s bar_t;

bar_t* bar_create(const config_t* cfg);

void bar_destroy(bar_t* bar);

int bar_unscaled_height(bar_t* bar);

// Check whether any widget state has changed and a redraw is needed.
// Updates internal widget state and detects dimension/scale changes.
bool bar_check_dirty(bar_t* bar, int width, int height, int scale);

// Draw the bar into img. Only call after bar_check_dirty() returned true.
void bar_draw(bar_t* bar, image_t* img);

#endif  // MINIBAR_BAR_H_
