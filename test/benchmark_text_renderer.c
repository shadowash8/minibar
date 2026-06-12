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

#include "../src/gfx/text_renderer.h"

#include <stddef.h>

#include <minitest.h>
#include "src/gfx/image.h"

BENCH_MAIN("text renderer") {
  BENCH_CASE("Draw string") {
    text_renderer_t* txt = text_renderer_create(NULL, 20);
    image_t* img = image_create(1024, 64, NULL, 0);

    const char* str = "Hello world! åäöÅÄÖ 01:23:21:00:23";

    BENCH_LOOP_BEGIN(10000);
    text_renderer_draw_string(
        txt, img, str, 0, img->height - 1, 0xffc080ffU, TEXT_ANCHOR_LEFT, TEXT_DIR_LTR, NULL, NULL);
    BENCH_LOOP_END();

    // (cleanup)
    image_destroy(img);
    text_renderer_destroy(txt);
  }
}
