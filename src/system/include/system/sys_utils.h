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

#ifndef MINIBAR_SYS_UTILS_H_
#define MINIBAR_SYS_UTILS_H_

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

/// @brief Joins a directory and a file name into a path.
///
/// The result is always of the form "dir/name", with exactly one '/' between the two parts (a
/// trailing '/' in |dir| results in "//", which is harmless to the file system APIs).
///
/// @param dir The directory part of the path.
/// @param name The name to append.
/// @returns a newly allocated path string that the caller must free, or NULL if either argument
/// is NULL or on allocation failure.
char* sys_join_path(const char* dir, const char* name);

/// @brief Check if an executable exists on PATH.
/// @param name The name (or path) of the executable.
/// @returns true if the executable exists and is executable.
bool sys_find_on_path(const char* name);

/// @brief Find the command of an external tool (e.g. a settings or screen lock program).
///
/// If @p configured is non-empty, it is used as is. Otherwise the first entry of @p candidates
/// whose program (the first space-separated token) exists on PATH is used.
///
/// @param configured The user-configured command (may be NULL or empty).
/// @param candidates A NULL-terminated array of fallback commands, in priority order. Each entry is
/// either a bare program name or a program name followed by arguments (may be NULL).
/// @returns a newly allocated command string that the caller must free, or NULL if no tool was
/// found.
char* sys_find_tool(const char* configured, const char* const* candidates);

/// @brief Split a command string into an argv array (destructively modifies @p cmd).
/// @param cmd The command string (will be modified).
/// @param argv Array to store token pointers.
/// @param max_args Maximum number of args (including NULL terminator).
/// @returns Number of arguments (not counting the NULL terminator).
int sys_parse_command(char* cmd, char** argv, int max_args);

/// @brief Launch a program in a child process (fork+exec).
///
/// The child runs in a new session, with the default signal mask and SIGCHLD disposition. Its
/// working directory is @p work_dir, or the user's home directory (falling back to the root
/// directory) if @p work_dir is NULL, empty or not accessible.
///
/// @param cmd The command string (e.g. "firefox" or "foot -T Terminal").
/// @param work_dir The working directory of the program (may be NULL).
/// @param quiet If true, suppress stdout/stderr from the child process.
void sys_launch_program(const char* cmd, const char* work_dir, bool quiet);

/// @brief Queue a program launch to be run from the main loop.
///
/// The command and working directory are copied, and the launch is deferred until the main loop
/// runs deferred work (see base/deferred.h). This lets pending UI changes (e.g. closing a menu or
/// the launcher) reach the compositor before the program is started. If the launch cannot be
/// queued, the program is launched immediately instead.
///
/// @param cmd The command string (e.g. "firefox" or "foot -T Terminal").
/// @param work_dir The working directory of the program (may be NULL).
/// @param quiet If true, suppress stdout/stderr from the child process.
void sys_launch_program_deferred(const char* cmd, const char* work_dir, bool quiet);

/// @brief Open a file with the user's preferred application (`xdg-open`, or `gio open` fallback).
/// @param path Absolute or relative path to the file (must not be NULL or empty).
void sys_open_file(const char* path);

/// @brief Queue opening a file to be run from the main loop (see base/deferred.h).
///
/// The path is copied and opened after pending UI changes (e.g. closing the launcher) reach the
/// compositor. If queuing fails, the file is opened immediately instead.
/// @param path Absolute or relative path to the file (must not be NULL or empty).
void sys_open_file_deferred(const char* path);

/// @brief Start a program with its standard output connected to a pipe (fork+exec).
///
/// The child runs with LC_ALL=C (so that its output is not localized), with its standard error
/// discarded, and is sent SIGTERM when the calling thread exits. The returned pipe is
/// close-on-exec. Use this for long-running tools whose output is consumed incrementally; use
/// sys_run_capture() for one-shot tools.
///
/// @param cmd The command string (e.g. "pactl subscribe").
/// @param[out] pid The process id of the child (only valid on success).
/// @returns the read end of the pipe (to be closed by the caller), or -1 on failure.
int sys_spawn_capture(const char* cmd, pid_t* pid);

/// @brief Run a program and capture its standard output (fork+exec, blocking).
///
/// The child runs with LC_ALL=C (so that its output is not localized) and with its standard error
/// discarded. The call blocks until the program exits, the output buffer is full or @p timeout_ms
/// has elapsed (in which case the program is killed).
///
/// @param cmd The command string (e.g. "wpctl get-volume @DEFAULT_AUDIO_SINK@").
/// @param[out] buf The buffer that receives the output (always NUL-terminated on return).
/// @param size The size of @p buf (output beyond size - 1 bytes is truncated).
/// @param timeout_ms The maximum time to wait for the program to finish (ms).
/// @returns true if the program was started and finished (or filled the buffer) before the
/// timeout.
bool sys_run_capture(const char* cmd, char* buf, size_t size, int timeout_ms);

#endif  // MINIBAR_SYS_UTILS_H_
