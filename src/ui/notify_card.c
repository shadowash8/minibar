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

#include <ui/notify_card.h>

#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <base/color.h>
#include <base/string_utils.h>
#include <gfx/gfx.h>
#include <gfx/image.h>
#include <text/text_bidi.h>
#include <text/text_renderer.h>

// Size of the text buffers (bytes). Stored notification texts are at most 1024 bytes long, which
// leaves room for an ellipsis.
#define TEXT_BUF_SIZE 1100

// U+2026 HORIZONTAL ELLIPSIS.
#define ELLIPSIS "\xe2\x80\xa6"

// U+00B7 MIDDLE DOT, between the application name and the time.
#define HEADER_SEPARATOR " \xc2\xb7 "

// U+00D7 MULTIPLICATION SIGN, the close button.
#define CLOSE_SYMBOL "\xc3\x97"

// The card geometry, derived from the font size.
typedef struct {
  int font_size;
  int line_h;       // Height of the header and summary lines.
  int body_line_h;  // Height of the body lines.
  int pad_x;        // Horizontal padding.
  int pad_y;        // Vertical padding.
  int close_size;   // Size of the (square) close button.
  int close_x;      // Left edge of the close button.
  int close_y;      // Top edge of the close button.
  int text_w;       // Width of the text area.
} card_layout_t;

static card_layout_t card_layout(text_renderer_t* txt, int width) {
  const int font_size = text_renderer_font_size(txt);
  card_layout_t layout = {
      .font_size = font_size,
      .line_h = (font_size * 3) / 2,
      .body_line_h = (font_size * 4) / 3,
      .pad_x = (font_size * 2) / 3,
      .pad_y = font_size / 3,
  };
  layout.close_size = layout.line_h;
  layout.close_x = width - layout.pad_y - layout.close_size;
  layout.close_y = layout.pad_y;
  layout.text_w = width - (2 * layout.pad_x);
  return layout;
}

// Copy text to a buffer (at most dst_size - 1 bytes, at a codepoint boundary), replacing control
// characters with spaces. Newlines are kept if keep_newlines is true.
static void sanitize_text(char* dst, size_t dst_size, const char* src, bool keep_newlines) {
  size_t pos = 0;
  while (src != NULL && *src != 0) {
    const char* next = src;
    const uint32_t codepoint = utf8_decode(&next);
    const size_t len = (size_t)(next - src);
    if (pos + len >= dst_size) {
      break;
    }
    if (codepoint == '\n' && keep_newlines) {
      dst[pos++] = '\n';
    } else if (is_control_codepoint(codepoint)) {
      dst[pos++] = ' ';
    } else {
      memcpy(&dst[pos], src, len);
      pos += len;
    }
    src = next;
  }
  dst[pos] = 0;
}

// Measure the first len bytes of a string.
static int measure_n(text_renderer_t* txt, const char* text, size_t len) {
  char buf[TEXT_BUF_SIZE];
  if (len >= sizeof(buf)) {
    len = sizeof(buf) - 1;
  }
  memcpy(buf, text, len);
  buf[len] = 0;
  return text_renderer_measure_string(txt, buf);
}

// Copy the first len bytes of a string to out, cut off with an ellipsis if they are wider than
// max_w, or if force_ellipsis is true (e.g. when more text follows).
static void fit_line(text_renderer_t* txt,
                     const char* text,
                     size_t len,
                     int max_w,
                     bool force_ellipsis,
                     char* out,
                     size_t out_size) {
  if (len + sizeof(ELLIPSIS) > out_size) {
    len = out_size - sizeof(ELLIPSIS);
    while (len > 0 && (((unsigned char)text[len]) & 0xc0U) == 0x80U) {
      --len;
    }
  }
  memcpy(out, text, len);
  out[len] = 0;
  if (!force_ellipsis && text_renderer_measure_string(txt, out) <= max_w) {
    return;
  }

  // Find the longest prefix (at a codepoint boundary) that fits together with the ellipsis, with a
  // binary search over the codepoint boundaries (the width grows with the length).
  size_t boundaries[TEXT_BUF_SIZE];
  size_t count = 0;
  boundaries[count++] = 0;
  for (const char* p = out; *p != 0;) {
    (void)utf8_decode(&p);
    boundaries[count++] = (size_t)(p - out);
  }
  size_t lo = 0;
  size_t hi = count - 1;
  while (lo < hi) {
    const size_t mid = (lo + hi + 1) / 2;
    char buf[TEXT_BUF_SIZE];
    memcpy(buf, text, boundaries[mid]);
    memcpy(&buf[boundaries[mid]], ELLIPSIS, sizeof(ELLIPSIS));
    if (text_renderer_measure_string(txt, buf) <= max_w) {
      lo = mid;
    } else {
      hi = mid - 1;
    }
  }

  // Drop trailing spaces before the ellipsis.
  size_t end = boundaries[lo];
  while (end > 0 && text[end - 1] == ' ') {
    --end;
  }
  memcpy(&out[end], ELLIPSIS, sizeof(ELLIPSIS));
}

// Find the next line of word wrapped text that fits in max_w. Returns the length of the line in
// bytes (excluding trailing spaces), and sets *next to the start of the following line.
static size_t wrap_line(text_renderer_t* txt, const char* text, int max_w, const char** next) {
  size_t best_end = 0;
  bool found = false;
  const char* pos = text;
  for (;;) {
    // Find the end of the next word.
    const char* word_end = pos;
    while (*word_end != 0 && *word_end != ' ' && *word_end != '\n') {
      ++word_end;
    }
    if (measure_n(txt, text, (size_t)(word_end - text)) > max_w) {
      break;
    }
    best_end = (size_t)(word_end - text);
    found = true;

    // Skip the spaces after the word. The line ends at a newline or at the end of the text.
    pos = word_end;
    while (*pos == ' ') {
      ++pos;
    }
    if (*pos == 0 || *pos == '\n') {
      break;
    }
  }

  if (!found) {
    // The first word does not fit: break it at the last codepoint that fits (at least one
    // codepoint, so that the text always advances).
    const char* end = text;
    (void)utf8_decode(&end);
    for (;;) {
      const char* candidate = end;
      if (*candidate == 0 || *candidate == ' ' || *candidate == '\n') {
        break;
      }
      (void)utf8_decode(&candidate);
      if (measure_n(txt, text, (size_t)(candidate - text)) > max_w) {
        break;
      }
      end = candidate;
    }
    best_end = (size_t)(end - text);
  }

  // The following line starts after any spaces and one newline.
  const char* following = text + best_end;
  while (*following == ' ') {
    ++following;
  }
  if (*following == '\n') {
    ++following;
  }
  *next = following;

  while (best_end > 0 && text[best_end - 1] == ' ') {
    --best_end;
  }
  return best_end;
}

// Count the body lines (at most max_lines).
static int count_body_lines(text_renderer_t* txt, const char* body, int max_w, int max_lines) {
  int lines = 0;
  for (const char* line = body; *line != 0 && lines < max_lines; ++lines) {
    (void)wrap_line(txt, line, max_w, &line);
  }
  return lines;
}

// Format the time of a notification: the time of day for today's notifications, otherwise the
// date.
static void format_time(char* dst, size_t dst_size, int64_t time_s) {
  dst[0] = 0;
  if (time_s <= 0) {
    return;
  }
  const time_t now = time(NULL);
  const time_t t = (time_t)time_s;
  struct tm now_tm;
  struct tm tm;
  if (localtime_r(&now, &now_tm) == NULL || localtime_r(&t, &tm) == NULL) {
    return;
  }
  const bool today = (tm.tm_year == now_tm.tm_year && tm.tm_yday == now_tm.tm_yday);
  if (strftime(dst, dst_size, today ? "%H:%M" : "%x", &tm) == 0) {
    dst[0] = 0;
  }
}

// Draw a line of text in a row, left aligned (or right aligned for right-to-left text).
static void draw_line(text_renderer_t* txt,
                      image_t* img,
                      const char* text,
                      int x,
                      int y,
                      int width,
                      int row_h,
                      int font_size,
                      color_t color) {
  if (text[0] == 0) {
    return;
  }
  const bool rtl = (primary_text_dir(text) == TEXT_DIR_RTL);
  const int baseline = y + (((row_h * 4) + (font_size * 3)) / 8);
  text_renderer_draw_string(txt,
                            img,
                            text,
                            rtl ? x + width : x,
                            baseline,
                            color,
                            rtl ? TEXT_ANCHOR_RIGHT : TEXT_ANCHOR_LEFT,
                            NULL,
                            NULL);
}

int notify_card_measure(text_renderer_t* txt,
                        const notify_card_t* card,
                        int width,
                        int max_body_lines) {
  const card_layout_t layout = card_layout(txt, width);
  int height = (2 * layout.pad_y) + layout.line_h;
  if (card->summary != NULL && card->summary[0] != 0) {
    height += layout.line_h;
  }
  char body[TEXT_BUF_SIZE];
  sanitize_text(body, sizeof(body), card->body, true);
  height += layout.body_line_h * count_body_lines(txt, body, layout.text_w, max_body_lines);
  return height;
}

void notify_card_draw(text_renderer_t* txt,
                      image_t* img,
                      const notify_card_t* card,
                      int x,
                      int y,
                      int width,
                      int max_body_lines,
                      const notify_card_colors_t* colors,
                      int close_button) {
  const card_layout_t layout = card_layout(txt, width);
  char text[TEXT_BUF_SIZE];
  char line[TEXT_BUF_SIZE];

  // A critical card has an accent bar at its left edge.
  if (card->critical) {
    const int bar_w = (layout.font_size + 4) / 5;
    const int height = notify_card_measure(txt, card, width, max_body_lines);
    gfx_blend_rect(img, x, y, bar_w, height, colors->accent);
  }

  // Close button.
  if (close_button > 0) {
    const int cx = x + layout.close_x;
    const int cy = y + layout.close_y;
    if (close_button > 1) {
      gfx_blend_rect(img, cx, cy, layout.close_size, layout.close_size, colors->focus);
    }
    const int baseline = cy + (((layout.close_size * 4) + (layout.font_size * 3)) / 8);
    text_renderer_draw_string(txt,
                              img,
                              CLOSE_SYMBOL,
                              cx + (layout.close_size / 2),
                              baseline,
                              close_button > 1 ? colors->fg : colors->dim,
                              TEXT_ANCHOR_CENTER,
                              NULL,
                              NULL);
  }

  // Header line: the application name and the time (it leaves room for the close button).
  int row_y = y + layout.pad_y;
  {
    char time_str[64];
    char header[TEXT_BUF_SIZE + 64];
    format_time(time_str, sizeof(time_str), card->time);
    sanitize_text(text, sizeof(text), card->app_name, false);
    if (text[0] != 0 && time_str[0] != 0) {
      (void)snprintf(header, sizeof(header), "%s" HEADER_SEPARATOR "%s", text, time_str);
    } else {
      (void)snprintf(header, sizeof(header), "%s%s", text, time_str);
    }
    const int header_w = layout.close_x - layout.pad_x - (layout.pad_x / 2);
    fit_line(txt, header, strlen(header), header_w, false, line, sizeof(line));
    draw_line(txt,
              img,
              line,
              x + layout.pad_x,
              row_y,
              header_w,
              layout.line_h,
              layout.font_size,
              colors->dim);
    row_y += layout.line_h;
  }

  // Summary line.
  if (card->summary != NULL && card->summary[0] != 0) {
    sanitize_text(text, sizeof(text), card->summary, false);
    fit_line(txt, text, strlen(text), layout.text_w, false, line, sizeof(line));
    draw_line(txt,
              img,
              line,
              x + layout.pad_x,
              row_y,
              layout.text_w,
              layout.line_h,
              layout.font_size,
              colors->fg);
    row_y += layout.line_h;
  }

  // Body lines (word wrapped). The last line gets an ellipsis if there is more text.
  sanitize_text(text, sizeof(text), card->body, true);
  const char* body = text;
  for (int lines = 0; *body != 0 && lines < max_body_lines; ++lines) {
    const char* next = NULL;
    const size_t len = wrap_line(txt, body, layout.text_w, &next);
    const bool last = (lines == max_body_lines - 1) && (*next != 0);
    if (last) {
      // Cut off the remaining text of the paragraph.
      size_t rest = 0;
      while (body[rest] != 0 && body[rest] != '\n') {
        ++rest;
      }
      fit_line(txt, body, rest, layout.text_w, true, line, sizeof(line));
    } else {
      fit_line(txt, body, len, layout.text_w, false, line, sizeof(line));
    }
    draw_line(txt,
              img,
              line,
              x + layout.pad_x,
              row_y,
              layout.text_w,
              layout.body_line_h,
              layout.font_size,
              colors->fg);
    row_y += layout.body_line_h;
    body = next;
  }
}

bool notify_card_hits_close(text_renderer_t* txt, int width, int x, int y) {
  const card_layout_t layout = card_layout(txt, width);
  return x >= layout.close_x && x < layout.close_x + layout.close_size && y >= layout.close_y &&
         y < layout.close_y + layout.close_size;
}
