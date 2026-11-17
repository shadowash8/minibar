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

#include <system/network.h>

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <threads.h>
#include <unistd.h>

#include <base/throttle.h>
#include <base/time_utils.h>
#include <base/wake.h>
#include <version.h>

#define LOG_MODULE "network"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#include "network_internal.h"

// Minimum time between status refreshes that are triggered by events (ms).
#define EVENT_REFRESH_INTERVAL_MS 500

// Time between periodic status refreshes (ms). When changes are reported to us (by NetworkManager
// or by the kernel) the periodic refresh is only a safety net, in case an event was missed. The
// kernel does not report changes of the WiFi signal strength, though.
#define POLL_INTERVAL_MS 2000             // Changes are not reported.
#define SAFETY_REFRESH_INTERVAL_MS 30000  // Changes are reported.
#define WIFI_REFRESH_INTERVAL_MS 10000    // Changes are reported by the kernel, and WiFi is up.

#define RECONNECT_INTERVAL_MS 5000       // Time between attempts to connect to the system bus (ms).
#define CHECK_RESULT_POLL_MS 1000        // Time between looks at the internet check result (ms).
#define INTERNET_POLL_INTERVAL_MS 12000  // Full internet connectivity check interval (ms).
#define WIFI_SCAN_INTERVAL_MS 10000      // Minimum time between WiFi scan requests (ms).

// All users share a single instance.
static network_t* s_instance;

//------------------------------------------------------------------------------------------------
// Remote host connectivity check thread.
//------------------------------------------------------------------------------------------------

#define REMOTE_HOST "example.com"
#define REMOTE_PORT 80
#define REMOTE_CONNECT_TIMEOUT_MS 3000

static int parse_http_status_code(const char* buf, const char* end) {
  const char* p = buf;
  // skip past "HTTP/1.x "
  while (p < end && *p && *p != ' ') {
    p++;
  }
  if (p < end && *p == ' ') {
    p++;
  }
  if (p + 2 >= end) {
    return 0;
  }
  if (p[0] >= '0' && p[0] <= '9' && p[1] >= '0' && p[1] <= '9' && p[2] >= '0' && p[2] <= '9') {
    return ((p[0] - '0') * 100) + ((p[1] - '0') * 10) + (p[2] - '0');
  }
  return 0;
}

static network_internet_t check_remote_host(const char* host, uint16_t port, int timeout_ms) {
  struct addrinfo hints = {0};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;

  char port_str[8];
  snprintf(port_str, sizeof(port_str), "%d", (int)port);

  struct addrinfo* ai = NULL;
  int ret = getaddrinfo(host, port_str, &hints, &ai);
  if (ret != 0 || !ai) {
    return NETWORK_INTERNET_LIMITED;
  }

  int fd = -1;
  for (struct addrinfo* rp = ai; rp; rp = rp->ai_next) {
    fd = socket(rp->ai_family, rp->ai_socktype | SOCK_CLOEXEC, rp->ai_protocol);
    if (fd < 0) {
      continue;
    }

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    if (connect(fd, rp->ai_addr, rp->ai_addrlen) == 0) {
      break;
    }

    if (errno == EINPROGRESS) {
      struct pollfd pfd = {.fd = fd, .events = POLLOUT};
      ret = poll(&pfd, 1, timeout_ms);
      if (ret > 0 && (pfd.revents & POLLOUT)) {
        int err = 0;
        socklen_t elen = sizeof(err);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) == 0 && err == 0) {
          break;
        }
      }
    }

    close(fd);
    fd = -1;
  }

  freeaddrinfo(ai);

  if (fd < 0) {
    return NETWORK_INTERNET_LIMITED;
  }

  // Send HTTP GET request
  char req[1024];
  int req_len = snprintf(req,
                         sizeof(req),
                         "GET / HTTP/1.0\r\n"
                         "Host: %s\r\n"
                         "User-Agent: minibar/" MINIBAR_VERSION
                         " (+https://codeberg.org/mbitsnbites/minibar)\r\n"
                         "Connection: close\r\n"
                         "\r\n",
                         host);

  ssize_t sent = send(fd, req, (size_t)req_len, MSG_NOSIGNAL);
  if (sent != req_len) {
    close(fd);
    return NETWORK_INTERNET_LIMITED;
  }

  // Read response
  char buf[4096];
  size_t total = 0;

  while (total < sizeof(buf) - 1) {
    struct pollfd pfd = {.fd = fd, .events = POLLIN};
    ret = poll(&pfd, 1, timeout_ms);
    if (ret <= 0) {
      break;
    }

    ssize_t n = recv(fd, buf + total, sizeof(buf) - 1 - total, 0);
    if (n <= 0) {
      break;
    }
    total += (size_t)n;
    // recv() never returns more than requested, so total < sizeof(buf).
    // NOLINTNEXTLINE(clang-analyzer-security.ArrayBound)
    buf[total] = 0;

    if (strstr(buf, "\r\n")) {
      break;
    }
  }

  close(fd);
  buf[total] = 0;

  int status_code = parse_http_status_code(buf, buf + total);
  if (status_code >= 200 && status_code < 300) {
    return NETWORK_INTERNET_FULL;
  }
  if (status_code >= 300 && status_code < 400) {
    return NETWORK_INTERNET_PORTAL;
  }
  return NETWORK_INTERNET_LIMITED;
}

static int worker_thread(void* arg) {
  network_t* self = (network_t*)arg;

  // Thread main loop.
  mtx_lock(&self->check_mtx);
  while (!self->terminate_thread) {
    mtx_unlock(&self->check_mtx);

    // Check if we're connected to the internet.
    network_internet_t result =
        check_remote_host(REMOTE_HOST, REMOTE_PORT, REMOTE_CONNECT_TIMEOUT_MS);
    atomic_store(&self->check_result, (int)result);

    // Weit for a message from the main thread (terminate or poll again).
    mtx_lock(&self->check_mtx);
    while (!self->query_pending && !self->terminate_thread) {
      cnd_wait(&self->check_cnd, &self->check_mtx);
    }
    if (self->terminate_thread) {
      break;
    }
    self->query_pending = false;
  }
  mtx_unlock(&self->check_mtx);

  LOG_INFO("internet connectivity check thread exiting");
  return 0;
}

//-------------------------------------------------------------------------------------------------
// Main network status provider entry point.
//-------------------------------------------------------------------------------------------------

// Query the system for the network status (may block for a short while).
static void refresh_status(network_t* self) {
  network_status_t status = {
      .strength = -1,
      .internet_status = NETWORK_INTERNET_UNKNOWN,
  };
  bool got_status = false;

#ifdef HAS_DBUS
  // Signals that were received before the query are covered by it. A signal that is received
  // during the query is dispatched afterwards, and triggers another refresh.
  network_nm_dispatch(self);
  self->nm_dirty = false;
  got_status = network_nm_get_status(self, &status);
  self->nm_tracked = got_status;
  network_nm_dispatch(self);
#endif  // HAS_DBUS
#if defined(HAS_RTNETLINK)
  self->rtnl_dirty = false;
  if (!got_status) {
    network_rtnetlink_get_status(&status);
  }
#endif  // HAS_RTNETLINK

  self->raw_status = status;
}

// Get the status to report: The most recently queried status, completed with the result of our own
// internet connectivity check when the system does not know the connectivity.
static network_status_t resolve_status(network_t* self, uint64_t now_ms) {
  network_status_t status = self->raw_status;

  // Fallback: If connectivity is UNKNOWN but a device has IP config, determine internet
  // connectivity via a background worker thread that tries to access the internet.
  if (status.internet_status == NETWORK_INTERNET_UNKNOWN && (status.lan_conn || status.wifi_conn)) {
    // We have a network connection, but we still don't know if it's full internet connectivity.
    status.internet_status = NETWORK_INTERNET_LIMITED;

    // Start a HTTP polling thread if it has not already been started.
    if (!self->thread_created) {
      if (thrd_create(&self->check_thread, worker_thread, self) == thrd_success) {
        self->thread_created = true;
      }
    }

    if (self->thread_created) {
      // Use a long interval for the internet connectivity check.
      if (throttle_ready(&self->internet_poll, now_ms)) {
        // Request from the thread to query the internet.
        mtx_lock(&self->check_mtx);
        self->query_pending = true;
        cnd_signal(&self->check_cnd);
        mtx_unlock(&self->check_mtx);
      }

      // Get the status, so far, from the thread.
      network_internet_t r = (network_internet_t)atomic_load(&self->check_result);
      if (r != NETWORK_INTERNET_UNKNOWN) {
        status.internet_status = r;
      }

      // Come back to pick up the result of the check.
      wake_at(now_ms + CHECK_RESULT_POLL_MS);
    }
  }

  return status;
}

//-------------------------------------------------------------------------------------------------
// Public API.
//-------------------------------------------------------------------------------------------------

network_t* network_create(void) {
  if (s_instance != NULL) {
    ++s_instance->ref_count;
    return s_instance;
  }

  network_t* self = (network_t*)calloc(1, sizeof(network_t));
  if (self == NULL) {
    return NULL;
  }
  if (mtx_init(&self->check_mtx, mtx_plain) != thrd_success) {
    free(self);
    return NULL;
  }
  if (cnd_init(&self->check_cnd) != thrd_success) {
    mtx_destroy(&self->check_mtx);
    free(self);
    return NULL;
  }
  atomic_init(&self->check_result, NETWORK_INTERNET_UNKNOWN);

  throttle_init(&self->event_refresh, EVENT_REFRESH_INTERVAL_MS);
  throttle_init(&self->internet_poll, INTERNET_POLL_INTERVAL_MS);
  throttle_init(&self->wifi_scan, WIFI_SCAN_INTERVAL_MS);

#ifdef HAS_DBUS
  self->watch_fd = -1;
  throttle_init(&self->reconnect, RECONNECT_INTERVAL_MS);
  network_nm_connect(self);
  throttle_restart(&self->reconnect, time_now_ms());
#endif
#ifdef HAS_RTNETLINK
  network_rtnetlink_listen(self);
#endif

  self->ref_count = 1;
  s_instance = self;
  return self;
}

void network_destroy(network_t* self) {
  if (self == NULL || --self->ref_count > 0) {
    return;
  }
  s_instance = NULL;

  // Terminate the thread, if any.
  if (self->thread_created) {
    mtx_lock(&self->check_mtx);
    self->terminate_thread = true;
    cnd_signal(&self->check_cnd);
    mtx_unlock(&self->check_mtx);
    thrd_join(self->check_thread, NULL);
  }
  cnd_destroy(&self->check_cnd);
  mtx_destroy(&self->check_mtx);

#ifdef HAS_DBUS
  network_nm_disconnect(self);
#endif
#ifdef HAS_RTNETLINK
  network_rtnetlink_unlisten(self);
#endif

  free(self);
}

// Check if an event says that the status has changed, and get the time between the periodic
// status refreshes.
static bool status_events(const network_t* self, uint32_t* refresh_interval_ms) {
  bool dirty = false;
  *refresh_interval_ms = POLL_INTERVAL_MS;
#ifdef HAS_RTNETLINK
  if (self->rtnl_fd >= 0) {
    dirty = self->rtnl_dirty;
    *refresh_interval_ms =
        self->raw_status.wifi_up ? WIFI_REFRESH_INTERVAL_MS : SAFETY_REFRESH_INTERVAL_MS;
  }
#endif
#ifdef HAS_DBUS
  // Note: The appearance of NetworkManager is also signalled when it is not used yet.
  dirty = dirty || self->nm_dirty;
  if (self->nm_tracked) {
    dirty = self->nm_dirty;
    *refresh_interval_ms = SAFETY_REFRESH_INTERVAL_MS;
  }
#endif
#if !defined(HAS_RTNETLINK) && !defined(HAS_DBUS)
  (void)self;
#endif
  return dirty;
}

void network_update(network_t* self, uint64_t now_ms) {
#ifdef HAS_DBUS
  if (self->conn == NULL && throttle_ready(&self->reconnect, now_ms)) {
    network_nm_connect(self);
  }
  network_nm_dispatch(self);
#endif

  // Changes of the status are reported to us by NetworkManager or by the kernel, so the status
  // only has to be queried then (and now and then, in case an event was missed). Without such
  // events the status is polled.
  uint32_t refresh_interval_ms;
  bool dirty = status_events(self, &refresh_interval_ms);
  if (now_ms >= self->next_refresh_ms || (dirty && throttle_ready(&self->event_refresh, now_ms))) {
    refresh_status(self);
    dirty = status_events(self, &refresh_interval_ms);
    self->next_refresh_ms = now_ms + refresh_interval_ms;
  }
  self->status = resolve_status(self, now_ms);

  // Ask to be called again when the next thing is due.
#ifdef HAS_DBUS
  if (self->conn == NULL) {
    wake_at(self->reconnect.next_ms);
  }
#endif
  wake_at(dirty ? self->event_refresh.next_ms : self->next_refresh_ms);
}

const network_status_t* network_get_status(const network_t* self) {
  return &self->status;
}

bool network_can_control_wifi(const network_t* self) {
#ifdef HAS_DBUS
  return self->conn != NULL && self->status.wifi_present;
#else
  (void)self;
  return false;
#endif
}

bool network_can_control_lan(const network_t* self) {
#ifdef HAS_DBUS
  return self->conn != NULL && self->status.lan_present;
#else
  (void)self;
  return false;
#endif
}

void network_set_wifi_enabled(network_t* self, bool enabled) {
#ifdef HAS_DBUS
  if (network_can_control_wifi(self)) {
    network_nm_set_wifi_enabled(self, enabled);
  }
#else
  (void)self;
  (void)enabled;
#endif
}

void network_set_lan_enabled(network_t* self, bool enabled) {
#ifdef HAS_DBUS
  if (network_can_control_lan(self)) {
    network_nm_set_lan_enabled(self, enabled);
  }
#else
  (void)self;
  (void)enabled;
#endif
}

void network_refresh_wifi_networks(network_t* self) {
#ifdef HAS_DBUS
  if (network_can_control_wifi(self)) {
    network_nm_refresh_wifi_networks(self);
    return;
  }
#endif
  self->num_wifi_networks = 0;
}

const network_wifi_t* network_get_wifi_networks(const network_t* self, int* count) {
  *count = self->num_wifi_networks;
  return self->wifi_networks;
}

bool network_wifi_can_connect(const network_wifi_t* network) {
  return network->conn_path[0] != 0 || network->open;
}

void network_connect_wifi(network_t* self, const network_wifi_t* network) {
#ifdef HAS_DBUS
  if (network_can_control_wifi(self)) {
    network_nm_connect_wifi(self, network);
  }
#else
  (void)self;
  (void)network;
#endif
}
