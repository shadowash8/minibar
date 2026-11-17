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

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#include <base/fd_watch.h>

#define LOG_MODULE "network"
#define LOG_ENABLE_DBG 0
#include <base/log.h>

#include "network_internal.h"

//-------------------------------------------------------------------------------------------------
// Kernel backend (rtnetlink and wireless extensions).
//-------------------------------------------------------------------------------------------------

#ifdef HAS_RTNETLINK

#include <linux/if.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <linux/wireless.h>
#include <sys/ioctl.h>

static void get_wifi_info_ioctl(const char* ifname, network_status_t* status) {
  int sock = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
  if (sock < 0) {
    return;
  }

  struct iwreq wrq;
  memset(&wrq, 0, sizeof(wrq));
  strncpy(wrq.ifr_name, ifname, IFNAMSIZ - 1);

  // SSID via SIOCGIWESSID.
  char ssid_buf[IW_ESSID_MAX_SIZE + 1] = {0};
  wrq.u.essid.pointer = ssid_buf;
  wrq.u.essid.length = sizeof(ssid_buf);
  if (ioctl(sock, SIOCGIWESSID, &wrq) == 0) {
    size_t len = wrq.u.essid.length;
    if (len > NETWORK_SSID_SIZE - 1) {
      len = NETWORK_SSID_SIZE - 1;
    }
    if (len > 0) {
      memcpy(status->ssid, ssid_buf, len);
      status->ssid[len] = 0;
    }
  }

  // Signal via SIOCGIWSTATS (best-effort).
  struct iw_statistics stats;
  memset(&stats, 0, sizeof(stats));
  wrq.u.data.pointer = &stats;
  wrq.u.data.length = sizeof(stats);
  if (ioctl(sock, SIOCGIWSTATS, &wrq) == 0) {
    if (stats.qual.updated & IW_QUAL_DBM) {
      int dbm = (int)(int8_t)stats.qual.level;
      int percent = ((dbm + 90) * 100) / 60;
      if (percent < 0) {
        percent = 0;
      } else if (percent > 100) {
        percent = 100;
      }
      status->strength = percent;
    }
  }

  close(sock);
}

bool network_rtnetlink_get_status(network_status_t* status) {
  int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE);
  if (fd < 0) {
    return false;
  }

  struct sockaddr_nl sa = {.nl_family = AF_NETLINK};
  if (bind(fd, (struct sockaddr*)&sa, sizeof(sa)) < 0) {
    close(fd);
    return false;
  }

  //--- Link dump ---------------------------------------------------------------

  struct {
    struct nlmsghdr nlh;
    struct ifinfomsg ifi;
  } link_req = {.nlh = {.nlmsg_len = NLMSG_LENGTH(sizeof(struct ifinfomsg)),
                        .nlmsg_type = RTM_GETLINK,
                        .nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP,
                        .nlmsg_seq = 1}};

  struct sockaddr_nl kernel = {.nl_family = AF_NETLINK};
  struct iovec link_iov = {.iov_base = &link_req, .iov_len = link_req.nlh.nlmsg_len};
  struct msghdr link_msg = {
      .msg_name = &kernel, .msg_namelen = sizeof(kernel), .msg_iov = &link_iov, .msg_iovlen = 1};
  if (sendmsg(fd, &link_msg, 0) < 0) {
    close(fd);
    return false;
  }

  struct {
    int index;
    char name[IFNAMSIZ];
    bool up;
    bool running;
    bool is_wifi;
    bool is_physical;
  } ifaces[32];
  int n_ifaces = 0;

  bool done = false;
  char buf[8192];

  while (!done) {
    struct iovec iov = {.iov_base = buf, .iov_len = sizeof(buf)};
    struct msghdr msg = {
        .msg_name = &kernel, .msg_namelen = sizeof(kernel), .msg_iov = &iov, .msg_iovlen = 1};
    ssize_t len = recvmsg(fd, &msg, 0);
    if (len <= 0) {
      break;
    }

    struct nlmsghdr* nlh;
    for (nlh = (struct nlmsghdr*)buf; NLMSG_OK(nlh, len); nlh = NLMSG_NEXT(nlh, len)) {
      if (nlh->nlmsg_type == NLMSG_DONE) {
        done = true;
        break;
      }
      if (nlh->nlmsg_type == NLMSG_ERROR) {
        continue;
      }
      if (nlh->nlmsg_type != RTM_NEWLINK || n_ifaces >= 32) {
        continue;
      }

      struct ifinfomsg* ifi = (struct ifinfomsg*)NLMSG_DATA(nlh);
      ifaces[n_ifaces].index = ifi->ifi_index;
      ifaces[n_ifaces].up = (ifi->ifi_flags & IFF_UP) != 0;
      ifaces[n_ifaces].running = (ifi->ifi_flags & IFF_RUNNING) != 0;
      ifaces[n_ifaces].name[0] = 0;

      struct rtattr* rta;
      unsigned int alen = IFLA_PAYLOAD(nlh);
      for (rta = IFLA_RTA(ifi); RTA_OK(rta, (int)alen); rta = RTA_NEXT(rta, alen)) {
        if (rta->rta_type == IFLA_IFNAME) {
          size_t nl = RTA_PAYLOAD(rta);
          if (nl >= IFNAMSIZ) {
            nl = IFNAMSIZ - 1;
          }
          memcpy(ifaces[n_ifaces].name, RTA_DATA(rta), nl);
          ifaces[n_ifaces].name[nl] = 0;
          break;
        }
      }

      if (ifaces[n_ifaces].name[0]) {
        char path[300];
        snprintf(path, sizeof(path), "/sys/class/net/%s/wireless", ifaces[n_ifaces].name);
        ifaces[n_ifaces].is_wifi = (access(path, F_OK) == 0);
        snprintf(path, sizeof(path), "/sys/class/net/%s/device", ifaces[n_ifaces].name);
        ifaces[n_ifaces].is_physical = (access(path, F_OK) == 0);
        n_ifaces++;
      }
    }
  }

  //--- Address dump ------------------------------------------------------------

  struct {
    struct nlmsghdr nlh;
    struct ifaddrmsg ifa;
  } addr_req = {.nlh = {.nlmsg_len = NLMSG_LENGTH(sizeof(struct ifaddrmsg)),
                        .nlmsg_type = RTM_GETADDR,
                        .nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP,
                        .nlmsg_seq = 2},
                .ifa = {.ifa_family = AF_UNSPEC}};

  struct iovec addr_iov = {.iov_base = &addr_req, .iov_len = addr_req.nlh.nlmsg_len};
  struct msghdr addr_msg = {
      .msg_name = &kernel, .msg_namelen = sizeof(kernel), .msg_iov = &addr_iov, .msg_iovlen = 1};
  if (sendmsg(fd, &addr_msg, 0) < 0) {
    close(fd);
    return false;
  }

  bool has_addr[32] = {false};

  done = false;
  while (!done) {
    struct iovec iov = {.iov_base = buf, .iov_len = sizeof(buf)};
    struct msghdr msg = {
        .msg_name = &kernel, .msg_namelen = sizeof(kernel), .msg_iov = &iov, .msg_iovlen = 1};
    ssize_t len = recvmsg(fd, &msg, 0);
    if (len <= 0) {
      break;
    }

    struct nlmsghdr* nlh;
    for (nlh = (struct nlmsghdr*)buf; NLMSG_OK(nlh, len); nlh = NLMSG_NEXT(nlh, len)) {
      if (nlh->nlmsg_type == NLMSG_DONE) {
        done = true;
        break;
      }
      if (nlh->nlmsg_type == NLMSG_ERROR) {
        continue;
      }
      if (nlh->nlmsg_type != RTM_NEWADDR) {
        continue;
      }

      struct ifaddrmsg* ifa = (struct ifaddrmsg*)NLMSG_DATA(nlh);
      if (ifa->ifa_family != AF_INET) {
        continue;
      }

      // Find matching interface
      for (int i = 0; i < n_ifaces; i++) {
        if (ifaces[i].index != (int)ifa->ifa_index) {
          continue;
        }

        struct rtattr* rta;
        unsigned int alen = IFA_PAYLOAD(nlh);
        for (rta = IFA_RTA(ifa); RTA_OK(rta, (int)alen); rta = RTA_NEXT(rta, alen)) {
          if (rta->rta_type == IFA_LOCAL || rta->rta_type == IFA_ADDRESS) {
            struct in_addr* addr = RTA_DATA(rta);
            if (addr->s_addr != 0 && addr->s_addr != htonl(INADDR_LOOPBACK)) {
              has_addr[i] = true;
            }
          }
        }
        break;
      }
    }
  }

  close(fd);

  for (int i = 0; i < n_ifaces; i++) {
    // Track device presence even when the interface is down.
    if (ifaces[i].is_wifi) {
      status->wifi_present = true;
      if (ifaces[i].up) {
        status->wifi_enabled = true;
      }
    } else if (ifaces[i].is_physical) {
      status->lan_present = true;
    }

    if (!ifaces[i].running) {
      continue;
    }
    if (ifaces[i].is_wifi) {
      status->wifi_up = true;
      if (has_addr[i]) {
        status->wifi_conn = true;
      }
    } else if (ifaces[i].is_physical) {
      status->lan_up = true;
      if (has_addr[i]) {
        status->lan_conn = true;
      }
    }
  }

  status->presence_known = true;

  // Get WiFi SSID and signal via ioctl for connected WiFi interfaces.
  for (int i = 0; i < n_ifaces; i++) {
    if (ifaces[i].is_wifi && ifaces[i].running && has_addr[i]) {
      if (status->ssid[0] == 0) {
        get_wifi_info_ioctl(ifaces[i].name, status);
      }
    }
  }

  return true;
}

// Called by the main loop when the kernel has sent notifications.
static void on_netlink_readable(void* user_data) {
  network_t* self = (network_t*)user_data;

  // The contents of the notifications are not used: any change means that the status is queried
  // again. Just empty the socket.
  char buf[4096];
  while (true) {
    const ssize_t count = recv(self->rtnl_fd, buf, sizeof(buf), MSG_DONTWAIT);
    if (count > 0 || (count < 0 && (errno == EINTR || errno == ENOBUFS))) {
      // Note: ENOBUFS means that notifications were lost, which is fine.
      continue;
    }
    if (count < 0 && errno == EAGAIN) {
      break;
    }

    // The socket is broken: Stop listening, and go back to polling.
    LOG_WARN("lost the network notification socket");
    network_rtnetlink_unlisten(self);
    break;
  }
  self->rtnl_dirty = true;
}

void network_rtnetlink_listen(network_t* self) {
  self->rtnl_fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_ROUTE);
  if (self->rtnl_fd < 0) {
    return;
  }

  struct sockaddr_nl sa = {
      .nl_family = AF_NETLINK,
      .nl_groups = RTMGRP_LINK | RTMGRP_IPV4_IFADDR,
  };
  if (bind(self->rtnl_fd, (struct sockaddr*)&sa, sizeof(sa)) < 0) {
    close(self->rtnl_fd);
    self->rtnl_fd = -1;
    return;
  }
  fd_watch_add(self->rtnl_fd, on_netlink_readable, self);
}

void network_rtnetlink_unlisten(network_t* self) {
  if (self->rtnl_fd >= 0) {
    fd_watch_remove(self->rtnl_fd);
    close(self->rtnl_fd);
    self->rtnl_fd = -1;
  }
}

#endif  // HAS_RTNETLINK
