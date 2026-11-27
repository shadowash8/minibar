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

#ifndef MINIBAR_UI_NOTIFY_CARD_H_
#define MINIBAR_UI_NOTIFY_CARD_H_

#include <stdbool.h>
#include <stdint.h>

struct image_s;
typedef struct image_s image_t;
struct text_renderer_s;
typedef struct text_renderer_s text_renderer_t;

/// @brief The content of a notification card.
///
/// A card shows a header line with the application name, the time and a close button, followed
/// by the summary and the body. The body is wrapped to the card width, and lines that do not fit
/// are cut off with an ellipsis.
typedef struct {
  const char* app_name;  ///< Name of the sending application (may be NULL or empty).
  const char* summary;   ///< Summary text (may be NULL or empty).
  const char* body;      ///< Body text, plain text with optional newlines (may be NULL or empty).
  int64_t time;          ///< Wall clock time (seconds since the epoch), or 0 to show no time.
  bool critical;         ///< true to mark the card as critical (an accent bar at the left edge).
} notify_card_t;

/// @brief The colors of a notification card (in RGBA8888 format).
typedef struct {
  uint32_t fg;      ///< Color of the summary and body texts.
  uint32_t dim;     ///< Color of the header line and the close button.
  uint32_t focus;   ///< Background color of the hovered close button.
  uint32_t accent;  ///< Color of the critical accent bar.
} notify_card_colors_t;

/// @brief Measure the height of a card.
/// @param txt The text renderer.
/// @param card The card content.
/// @param width The card width in pixels.
/// @param max_body_lines The maximum number of body lines.
/// @returns The height of the card in pixels.
int notify_card_measure(text_renderer_t* txt,
                        const notify_card_t* card,
                        int width,
                        int max_body_lines);

/// @brief Draw a card (the background is not drawn).
/// @param txt The text renderer.
/// @param img The target image.
/// @param card The card content.
/// @param x The left edge of the card in @p img.
/// @param y The top edge of the card in @p img.
/// @param width The card width in pixels.
/// @param max_body_lines The maximum number of body lines.
/// @param colors The card colors.
/// @param close_button 0 to hide the close button, 1 to show it, or 2 to show it highlighted
/// (e.g. while it is hovered).
void notify_card_draw(text_renderer_t* txt,
                      image_t* img,
                      const notify_card_t* card,
                      int x,
                      int y,
                      int width,
                      int max_body_lines,
                      const notify_card_colors_t* colors,
                      int close_button);

/// @brief Check whether a position is on the close button of a card.
/// @param txt The text renderer.
/// @param width The card width in pixels.
/// @param x The x coordinate, relative to the left edge of the card.
/// @param y The y coordinate, relative to the top edge of the card.
/// @returns true if the position is on the close button.
bool notify_card_hits_close(text_renderer_t* txt, int width, int x, int y);

#endif  // MINIBAR_UI_NOTIFY_CARD_H_
