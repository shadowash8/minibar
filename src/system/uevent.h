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

#ifndef MINIBAR_UEVENT_H_
#define MINIBAR_UEVENT_H_

#include <stdbool.h>
#include <stddef.h>

// Kernel uevents (device added, removed or changed), shared by the services of the system module.
// All subscribers share one netlink socket, which is an event source of the main loop (see
// base/fd_watch.h) for as long as there is a subscriber.

// Called from the main loop when the kernel has reported an event for the subsystem, and when
// events were lost (so that the subscriber can not know whether its state is still valid). It may
// be called several times for a burst of events, so it should only take note of the change.
typedef void (*uevent_fn_t)(void* user_data);

// Subscribe to the events of a subsystem (e.g. "power_supply"). The subsystem string must outlive
// the subscription. Returns false if uevents are not available, in which case the caller has to
// find out about changes in another way (e.g. with a timer).
bool uevent_subscribe(const char* subsystem, uevent_fn_t fn, void* user_data);

// Remove a subscription. This is a no-op if there is no such subscription.
void uevent_unsubscribe(uevent_fn_t fn, void* user_data);

// Check whether a uevent message ("action@devpath\0KEY=value\0...") is about a subsystem.
bool uevent_is_subsystem(const char* msg, size_t len, const char* subsystem);

#endif  // MINIBAR_UEVENT_H_
