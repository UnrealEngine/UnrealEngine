"""Connections without a valid hello: they neither keep the daemon alive nor pile up (at most 16 wait for their
hello; a new one closes the oldest). Any platform (thread counts need Windows or Linux)."""
import socket
import threading
import time

from common import (IS_LINUX, IS_WINDOWS, Proxy, check, daemon_state, env_for, fatal, fresh_state, info, is_running,
                    kill_server, need, need_daemon_state, process_start_time, report, require_exe, section, stop_daemons,
                    thread_count, wait_until)

require_exe()
# The daemon's documented limit, and the connections this test opens.
MAX_PENDING = 16
NUM_RAW = 40

section("connections without a hello do not keep the daemon alive")
state = fresh_state("limits_idle")
p = Proxy(env_for(state, "limits-idle"))
need(p.rpc(1, "ping"), "proxy answered")
st = need_daemon_state(state)
started = process_start_time(st["pid"])
stop_churn = threading.Event()
# When each connection without a hello was made.
opened = []


def churn():
    held = []
    while not stop_churn.is_set():
        try:
            held.append((time.monotonic(), socket.create_connection(("127.0.0.1", st["port"]), timeout=2)))
            opened.append(held[-1][0])
        except OSError:
            pass
        while held and time.monotonic() - held[0][0] > 9:
            held.pop(0)[1].close()
        time.sleep(1)
    for _, sock in held:
        sock.close()


threading.Thread(target=churn, daemon=True).start()
time.sleep(1.5)
p.close()
# The last proxy has exited: the daemon's grace runs from here.
t0 = time.monotonic()
# Neither before its grace is over (a daemon that crashed, or ignored the grace, would pass the bound below) nor long
# after.
time.sleep(max(0.0, t0 + 2.0 - time.monotonic()))
check(is_running(st["pid"], started), "daemon still running 2 s after the last proxy exited (grace 3 s)")
gone = wait_until(lambda: not is_running(st["pid"], started), 13, 0.25)
t_gone = time.monotonic()
check(gone and t_gone - t0 >= 2.5,
      f"daemon exited after its 3 s grace while a connection without a hello opened every second ({round(t_gone - t0, 1)} s)")
stop_churn.set()
# Otherwise the daemon had nothing to ignore, and the check above tested only the grace.
during_grace = sum(t0 <= t <= t_gone for t in opened)
check(during_grace >= 2, f"connections without a hello were made during the grace ({during_grace}; {len(opened)} in all)")
if not gone:
    kill_server(st["pid"], started)

section("connections waiting for their hello are capped; a proxy still gets in")
state = fresh_state("limits_pending")
p = Proxy(env_for(state, "limits-pending", grace=5))
need(p.rpc(1, "ping"), "proxy answered")
st = need_daemon_state(state)
started = process_start_time(st["pid"])
base_threads = thread_count(st["pid"])
raw = []
for i in range(NUM_RAW):
    try:
        # A daemon that stopped accepting would otherwise keep a connect waiting through the SYN retries.
        raw.append(socket.create_connection(("127.0.0.1", st["port"]), timeout=5))
    except OSError as e:
        fatal(f"connection {i + 1} of {NUM_RAW} without a hello accepted ({e!r})")
    time.sleep(0.01)  # accepted in order, so "the oldest" is well defined
closed = set()


def poll_closed():
    """Whether the daemon closed enough connections. A connection is closed at its end or on an error; anything the
    daemon sent before the end (a rejection line, say) is read here, so it never makes a closed connection look open."""
    for i, sock in enumerate(raw):
        if i in closed:
            continue
        sock.settimeout(0.01)
        try:
            while sock.recv(65536):
                pass
            closed.add(i)
        except socket.timeout:
            pass
        except OSError:
            closed.add(i)
    return len(closed) >= NUM_RAW - MAX_PENDING


# Well within the 10 s hello timeout, after which every waiting connection is closed.
wait_until(poll_closed, 5, 0.1)
threads = thread_count(st["pid"])
still_open = sorted(set(range(NUM_RAW)) - closed)
check(still_open == list(range(NUM_RAW - MAX_PENDING, NUM_RAW)),
      f"the daemon closed the {NUM_RAW - MAX_PENDING} oldest waiting connections and kept the newest {MAX_PENDING} (open: {still_open})")
if threads is not None and base_threads is not None:
    info(f"daemon threads: {base_threads} before, {threads} with {NUM_RAW} connections opened without a hello")
    # A connection has a reader and a writer thread, so the cap allows 32 more; without it, 40 connections took 80 more.
    check(threads - base_threads <= 2 * MAX_PENDING + 4, f"threads for waiting connections bounded by the cap ({threads - base_threads} more)")
elif IS_WINDOWS or IS_LINUX:
    check(False, f"the daemon's thread count read ({base_threads} before, {threads} after)")
else:
    info("skipped: the daemon's thread count; it is read on Windows and Linux only")
p2 = Proxy(env_for(state, "limits-pending-2", grace=5))
t0 = time.monotonic()
answer = p2.rpc(1, "ping", timeout=20)
seconds = time.monotonic() - t0
# By the daemon that capped the connections, not by a new one that p2 started after a crash.
serving = daemon_state(state) or {}
check(answer is not None and "result" in answer and is_running(st["pid"], started) and serving.get("pid") == st["pid"],
      f"a new proxy still connected to the same daemon and was answered ({seconds:.2f} s; daemon pid {st['pid']}, the "
      f"state file names {serving.get('pid')})")
for sock in raw:
    sock.close()
p.close()
p2.close()
gone = wait_until(lambda: not is_running(st["pid"], started), 15, 0.25)
check(gone, "daemon exited after its 5 s grace once the proxies left")
if not gone:
    kill_server(st["pid"], started)
# A daemon that p2 started after a crash.
stop_daemons(state)

report()
