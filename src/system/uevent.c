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

#include "uevent.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#ifdef __linux__
#include <errno.h>
#include <linux/netlink.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#endif  // __linux__

#ifdef __linux__
#include <base/fd_watch.h>
#endif  // __linux__

#define LOG_MODULE "uevent"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

bool uevent_is_subsystem(const char* msg, size_t len, const char* subsystem) {
  static const char key[] = "SUBSYSTEM=";
  const size_t key_len = sizeof(key) - 1;
  const size_t value_len = strlen(subsystem);
  size_t pos = 0;
  while (pos < len) {
    const char* field = &msg[pos];
    const size_t field_len = strnlen(field, len - pos);
    if (field_len == key_len + value_len && memcmp(field, key, key_len) == 0 &&
        memcmp(field + key_len, subsystem, value_len) == 0) {
      return true;
    }
    pos += field_len + 1;
  }
  return false;
}

#ifdef __linux__

// The kernel uevent multicast group.
#define UEVENT_GROUP_KERNEL 1U

// One per service that listens to uevents (battery and brightness).
#define MAX_SUBSCRIBERS 2

typedef struct {
  const char* subsystem;
  uevent_fn_t fn;
  void* user_data;
} subscriber_t;

static subscriber_t s_subscribers[MAX_SUBSCRIBERS];
static int s_count;
static int s_fd = -1;

static void on_readable(void* user_data) {
  (void)user_data;

  // Drain the socket. Several events usually come in a burst (e.g. both the AC adapter and the
  // battery report a change when the power is connected).
  for (;;) {
    char buf[4096];
    struct sockaddr_nl sender = {0};
    socklen_t sender_len = sizeof(sender);
    const ssize_t len = recvfrom(s_fd, buf, sizeof(buf), 0, (struct sockaddr*)&sender, &sender_len);
    if (len < 0 && errno != ENOBUFS) {
      break;
    }

    // When events were lost we can not tell whether any of them was relevant, so tell everyone.
    const bool lost = len < 0;
    const bool from_kernel = sender_len == sizeof(sender) && sender.nl_pid == 0;
    if (!lost && !from_kernel) {
      continue;
    }
    for (int i = 0; i < s_count; ++i) {
      const subscriber_t* sub = &s_subscribers[i];
      if (lost || uevent_is_subsystem(buf, (size_t)len, sub->subsystem)) {
        sub->fn(sub->user_data);
      }
    }
  }
}

static int open_socket(void) {
  const int fd =
      socket(AF_NETLINK, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, NETLINK_KOBJECT_UEVENT);
  if (fd < 0) {
    LOG_WARN("could not create a uevent socket: %s", strerror(errno));
    return -1;
  }
  struct sockaddr_nl addr = {.nl_family = AF_NETLINK, .nl_groups = UEVENT_GROUP_KERNEL};
  if (bind(fd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
    LOG_WARN("could not bind the uevent socket: %s", strerror(errno));
    close(fd);
    return -1;
  }
  return fd;
}

bool uevent_subscribe(const char* subsystem, uevent_fn_t fn, void* user_data) {
  if (s_count >= MAX_SUBSCRIBERS) {
    LOG_ERR("too many subscribers (increase MAX_SUBSCRIBERS)");
    return false;
  }
  if (s_fd < 0) {
    s_fd = open_socket();
    if (s_fd < 0) {
      return false;
    }
    fd_watch_add(s_fd, on_readable, NULL);
  }
  s_subscribers[s_count++] = (subscriber_t){
      .subsystem = subsystem,
      .fn = fn,
      .user_data = user_data,
  };
  return true;
}

void uevent_unsubscribe(uevent_fn_t fn, void* user_data) {
  for (int i = 0; i < s_count; ++i) {
    if (s_subscribers[i].fn == fn && s_subscribers[i].user_data == user_data) {
      s_subscribers[i] = s_subscribers[--s_count];
      break;
    }
  }
  if (s_count == 0 && s_fd >= 0) {
    fd_watch_remove(s_fd);
    close(s_fd);
    s_fd = -1;
  }
}

#else  // __linux__

bool uevent_subscribe(const char* subsystem, uevent_fn_t fn, void* user_data) {
  (void)subsystem;
  (void)fn;
  (void)user_data;
  return false;
}

void uevent_unsubscribe(uevent_fn_t fn, void* user_data) {
  (void)fn;
  (void)user_data;
}

#endif  // __linux__
