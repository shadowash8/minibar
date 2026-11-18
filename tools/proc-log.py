#!/usr/bin/env python3
"""Log the memory usage and CPU time of a process as CSV.

Samples /proc/PID at a fixed interval until interrupted (CTRL+C, "q", SIGTERM, SIGHUP) or until
the process exits, and then prints a summary (including the average CPU usage) to stderr.

The user and system CPU times come from /proc/PID/stat and have clock tick resolution (usually
10 ms). The total CPU time is the sum of the scheduler run times of all threads
(/proc/PID/task/TID/schedstat), which have nanosecond resolution, so that the CPU usage of a mostly
idle process can be measured. It falls back to user + system time when schedstat is not available.
"""

import argparse
import os
import select
import signal
import sys
import termios
import time
import tty

CLK_TCK = os.sysconf("SC_CLK_TCK")
CSV_HEADER = "elapsed_s,rss_kb,peak_rss_kb,cpu_user_s,cpu_sys_s,cpu_total_s"


def read_file(path):
    with open(path, "rb") as f:
        return f.read().decode("utf-8", "replace")


def read_stat(pid):
    """Return the fields of /proc/PID/stat that follow the process name (field 3 is index 0)."""
    # The process name is enclosed in parentheses and may itself contain spaces and parentheses.
    return read_file(f"/proc/{pid}/stat").rsplit(")", 1)[1].split()


def read_comm(pid):
    return read_file(f"/proc/{pid}/comm").rstrip("\n")


class ThreadRunTime:
    """Accumulates the scheduler run time (in ns) of all threads of a process, past and present.

    The run time of a thread that exits is accounted for up until the last time that it was seen.
    """

    def __init__(self, pid):
        self._pid = pid
        self._threads = {}  # TID -> run time in ns.
        self._exited_ns = 0

    def read(self):
        """Return the total run time in seconds, or None if it is not available."""
        try:
            tids = os.listdir(f"/proc/{self._pid}/task")
        except OSError:
            return None
        current = {}
        for tid in tids:
            try:
                current[tid] = int(read_file(f"/proc/{self._pid}/task/{tid}/schedstat").split()[0])
            except (OSError, IndexError, ValueError):
                continue
        if not current:
            return None
        for tid, ns in self._threads.items():
            # A TID that is gone, or that was reused by a new thread (the run time went backwards).
            if current.get(tid, -1) < ns:
                self._exited_ns += ns
        self._threads = current
        return (self._exited_ns + sum(current.values())) / 1e9


def sample(pid, run_time):
    """Return (rss_kb, peak_rss_kb, cpu_user_s, cpu_sys_s, cpu_total_s), or None if the process is
    gone."""
    try:
        stat = read_stat(pid)
        status = read_file(f"/proc/{pid}/status")
    except (OSError, IndexError):
        return None
    mem = {}
    for line in status.splitlines():
        key, _, value = line.partition(":")
        if key in ("VmRSS", "VmHWM"):
            mem[key] = int(value.split()[0])
    if len(mem) != 2:
        # Zombies and kernel threads have no memory information.
        return None
    cpu_user = int(stat[11]) / CLK_TCK
    cpu_sys = int(stat[12]) / CLK_TCK
    cpu_total = run_time.read()
    if cpu_total is None:
        cpu_total = cpu_user + cpu_sys
    return mem["VmRSS"], mem["VmHWM"], cpu_user, cpu_sys, cpu_total


def find_pid(name):
    """Find the PID of the process called name. Returns None if there is no such process."""
    ppids = {}
    matches = {}  # PID -> start time.
    for entry in os.listdir("/proc"):
        if not entry.isdigit():
            continue
        pid = int(entry)
        try:
            stat = read_stat(pid)
            comm = read_comm(pid)
            argv0 = read_file(f"/proc/{pid}/cmdline").split("\0", 1)[0]
        except (OSError, IndexError):
            continue
        ppids[pid] = int(stat[1])
        if pid != os.getpid() and name in (comm, os.path.basename(argv0)):
            matches[pid] = int(stat[19])
    if not matches:
        return None

    def has_matching_ancestor(pid):
        seen = set()
        pid = ppids.get(pid, 0)
        while pid > 0 and pid not in seen:
            if pid in matches:
                return True
            seen.add(pid)
            pid = ppids.get(pid, 0)
        return False

    # Prefer the top-most process of a process tree, and the oldest of unrelated instances.
    roots = sorted((p for p in matches if not has_matching_ancestor(p)), key=lambda p: (matches[p], p))
    if len(roots) > 1:
        candidates = ", ".join(str(p) for p in roots)
        print(f'Several "{name}" processes found ({candidates}), using the oldest', file=sys.stderr)
    return roots[0]


class QuitWaiter:
    """Waits for a deadline, a termination signal or a "q" key press."""

    SIGNALS = (signal.SIGINT, signal.SIGTERM, signal.SIGHUP)

    def __enter__(self):
        self._rfd, self._wfd = os.pipe()
        os.set_blocking(self._rfd, False)
        os.set_blocking(self._wfd, False)
        self._old_wakeup_fd = signal.set_wakeup_fd(self._wfd, warn_on_full_buffer=False)
        self._old_handlers = {s: signal.signal(s, lambda *_: None) for s in self.SIGNALS}

        # Read single key presses when we are the foreground process of a terminal.
        self._tty_fd = None
        self._tty_attrs = None
        try:
            fd = sys.stdin.fileno()
            if os.isatty(fd) and os.tcgetpgrp(fd) == os.getpgrp():
                self._tty_attrs = termios.tcgetattr(fd)
                tty.setcbreak(fd)
                self._tty_fd = fd
        except (OSError, ValueError, termios.error):
            pass
        return self

    def __exit__(self, *_):
        if self._tty_attrs is not None:
            termios.tcsetattr(sys.stdin.fileno(), termios.TCSADRAIN, self._tty_attrs)
        signal.set_wakeup_fd(self._old_wakeup_fd)
        for sig, handler in self._old_handlers.items():
            signal.signal(sig, handler)
        os.close(self._rfd)
        os.close(self._wfd)

    def wait(self, deadline):
        """Wait until deadline (time.monotonic()). Returns a reason to quit, or None."""
        while True:
            timeout = deadline - time.monotonic()
            if timeout <= 0:
                return None
            fds = [self._rfd] + ([self._tty_fd] if self._tty_fd is not None else [])
            readable, _, _ = select.select(fds, [], [], timeout)
            if self._rfd in readable:
                return signal.Signals(os.read(self._rfd, 64)[0]).name
            if self._tty_fd in readable:
                key = os.read(self._tty_fd, 64)
                if not key:
                    self._tty_fd = None
                elif b"q" in key.lower():
                    return '"q" pressed'


def print_summary(pid, name, reason, rows):
    first, last = rows[0], rows[-1]
    duration = last[0] - first[0]
    cpu_user = last[3] - first[3]
    cpu_sys = last[4] - first[4]
    cpu_total = last[5] - first[5]
    avg_cpu = f"{100 * cpu_total / duration:.4f} %" if duration > 0 else "n/a"
    rss = [row[1] for row in rows]
    samples = "sample" if len(rows) == 1 else "samples"
    print(
        f"--- summary for PID {pid} ({name}), stopped by: {reason} ---\n"
        f"Log period:      {duration:.3f} s ({len(rows)} {samples})\n"
        f"CPU time:        {cpu_total:.6f} s (user {cpu_user:.3f} s, sys {cpu_sys:.3f} s)\n"
        f"Average CPU:     {avg_cpu}\n"
        f"RSS (kB):        min {min(rss)}, avg {sum(rss) / len(rss):.1f}, max {max(rss)}\n"
        f"Peak RSS (kB):   {last[2]}",
        file=sys.stderr,
    )


def positive_float(text):
    value = float(text)
    if not value > 0:
        raise argparse.ArgumentTypeError("must be greater than zero")
    return value


def main():
    parser = argparse.ArgumentParser(
        description="Log the memory usage (current and peak resident set size) and the accumulated "
        'CPU time of a process as CSV. Runs until interrupted (CTRL+C, "q", SIGTERM or SIGHUP) or '
        "until the process exits, and then prints a summary to stderr."
    )
    parser.add_argument(
        "process",
        metavar="PID|NAME",
        help="process ID or process name (with several matching processes, the top-most parent is used)",
    )
    parser.add_argument(
        "-i", "--interval", type=positive_float, default=1.0, help="sample interval in seconds (default: 1.0)"
    )
    parser.add_argument("-o", "--output", metavar="FILE", help="write the CSV to FILE instead of stdout")
    args = parser.parse_args()

    if args.process.isdigit():
        pid = int(args.process)
    else:
        pid = find_pid(args.process)
        if pid is None:
            sys.exit(f'{parser.prog}: no process named "{args.process}" found')

    run_time = ThreadRunTime(pid)
    if sample(pid, run_time) is None:
        sys.exit(f"{parser.prog}: unable to read the memory and CPU usage of PID {pid}")
    name = read_comm(pid)
    print(f'Logging PID {pid} ({name}), press "q" or CTRL+C to stop', file=sys.stderr)

    out = open(args.output, "w", encoding="ascii") if args.output else sys.stdout
    rows = []
    start = None

    def log_sample():
        nonlocal start
        values = sample(pid, run_time)
        if values is None:
            return False
        now = time.monotonic()
        if start is None:
            start = now
        rss_kb, peak_rss_kb, cpu_user, cpu_sys, cpu_total = values
        rows.append((now - start, rss_kb, peak_rss_kb, cpu_user, cpu_sys, cpu_total))
        print(
            f"{now - start:.3f},{rss_kb},{peak_rss_kb},{cpu_user:.3f},{cpu_sys:.3f},{cpu_total:.6f}",
            file=out,
            flush=True,
        )
        return True

    try:
        with QuitWaiter() as waiter:
            print(CSV_HEADER, file=out, flush=True)
            reason = None
            while reason is None:
                if not log_sample():
                    reason = "process exited"
                    break
                # Sample at fixed points in time to avoid drift, and skip the points that we missed.
                elapsed = time.monotonic() - start
                deadline = start + (int(elapsed / args.interval) + 1) * args.interval
                reason = waiter.wait(deadline)
                if reason is not None:
                    # Make the log cover the whole period up until now.
                    log_sample()
    except BrokenPipeError:
        reason = "output closed"
        # Prevent another error when Python flushes stdout at exit.
        os.dup2(os.open(os.devnull, os.O_WRONLY), sys.stdout.fileno())
    finally:
        if out is not sys.stdout:
            out.close()

    if rows:
        print_summary(pid, name, reason, rows)


if __name__ == "__main__":
    main()
