//-------------------------------------------------------------------------------------------------
// Copyright (c) 2020-2025 Daniel Eklöf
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

#ifndef MINIBAR_LOG_H_
#define MINIBAR_LOG_H_

#include <stdbool.h>

enum log_colorize { LOG_COLORIZE_NEVER, LOG_COLORIZE_ALWAYS, LOG_COLORIZE_AUTO };
enum log_facility { LOG_FACILITY_USER, LOG_FACILITY_DAEMON };
enum log_class { LOG_CLASS_ERROR, LOG_CLASS_WARNING, LOG_CLASS_INFO, LOG_CLASS_DEBUG };

void log_init(enum log_colorize colorize,
              bool do_syslog,
              enum log_facility syslog_facility,
              enum log_class syslog_level);
void log_deinit(void);

void log_msg(enum log_class log_class,
             const char* module,
             const char* file,
             int lineno,
             const char* fmt,
             ...) __attribute__((format(printf, 5, 6)));

void log_errno(enum log_class log_class,
               const char* module,
               const char* file,
               int lineno,
               const char* fmt,
               ...) __attribute__((format(printf, 5, 6)));

void log_errno_provided(enum log_class log_class,
                        const char* module,
                        const char* file,
                        int lineno,
                        int _errno,
                        const char* fmt,
                        ...) __attribute__((format(printf, 6, 7)));

#define LOG_ERR(fmt, ...) \
  log_msg(LOG_CLASS_ERROR, LOG_MODULE, __FILE__, __LINE__, fmt, ##__VA_ARGS__)
#define LOG_ERRNO(fmt, ...) \
  log_errno(LOG_CLASS_ERROR, LOG_MODULE, __FILE__, __LINE__, fmt, ##__VA_ARGS__)
#define LOG_ERRNO_P(fmt, _errno, ...) \
  log_errno_provided(LOG_CLASS_ERROR, LOG_MODULE, __FILE__, __LINE__, _errno, fmt, ##__VA_ARGS__)
#define LOG_WARN(fmt, ...) \
  log_msg(LOG_CLASS_WARNING, LOG_MODULE, __FILE__, __LINE__, fmt, ##__VA_ARGS__)
#define LOG_INFO(fmt, ...) \
  log_msg(LOG_CLASS_INFO, LOG_MODULE, __FILE__, __LINE__, fmt, ##__VA_ARGS__)

#if defined(LOG_ENABLE_DBG) && LOG_ENABLE_DBG
#define LOG_DBG(fmt, ...) \
  log_msg(LOG_CLASS_DEBUG, LOG_MODULE, __FILE__, __LINE__, fmt, ##__VA_ARGS__)
#else
#define LOG_DBG(fmt, ...)
#endif

#endif  // MINIBAR_LOG_H_
