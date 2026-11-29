# SPDX-License-Identifier: GPL-2.0-or-later
"""Read-only idle-exit and reactivation tests on a private D-Bus."""
import ast
import os
from pathlib import Path
import re
import shlex
import signal
import subprocess
import sys
import tempfile
import time
from xml.sax.saxutils import escape

NAME = "org.freedesktop.locale1"
OBJ = "/org/freedesktop/locale1"
BUS = "org.freedesktop.DBus"
BIN = str(Path(sys.argv[1]).resolve())


def until(check, seconds=10):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if check():
            return
        time.sleep(0.1)
    raise AssertionError("condition did not become true")


with tempfile.TemporaryDirectory(prefix="localed-idle-") as tmp:
    root = Path(tmp)
    services = root / "services"
    services.mkdir()
    address = "unix:path=" + str(root / "bus")
    env = dict(os.environ, DBUS_SYSTEM_BUS_ADDRESS=address)
    (services / (NAME + ".service")).write_text(
        "[D-BUS Service]\nName=" + NAME + "\nExec=" +
        shlex.quote(BIN) + " --idle-timeout=2 --no-desktop-companion\n"
    )
    conf = root / "bus.conf"
    conf.write_text(
        "<busconfig><type>session</type><listen>" + escape(address) +
        "</listen><servicedir>" + escape(str(services)) +
        '</servicedir><policy context="default">'
        '<allow send_destination="*"/><allow receive_sender="*"/>'
        '<allow own="*"/></policy></busconfig>'
    )

    def call(dest, path, method, *args):
        return subprocess.check_output(
            ["gdbus", "call", "--system", "--timeout", "3", "--dest", dest,
             "--object-path", path, "--method", method, *args],
            env=env, text=True, stderr=subprocess.STDOUT, timeout=5,
        ).strip()

    def bus_call(method, *args):
        return call(BUS, "/org/freedesktop/DBus", BUS + "." + method, *args)

    def owned():
        return bus_call("NameHasOwner", NAME) == "(true,)"

    def owner():
        return ast.literal_eval(bus_call("GetNameOwner", NAME))[0]

    def status():
        return call(NAME, OBJ, BUS + ".Properties.Get", NAME, "Locale")

    invalid = subprocess.run([BIN, "--idle-timeout=-1"], env=env,
                             capture_output=True, text=True, timeout=5)
    assert invalid.returncode == 1, invalid

    bus = subprocess.Popen(["dbus-daemon", "--nofork", "--nopidfile",
                            "--config-file=" + str(conf)], env=env)
    persistent = None
    try:
        until(lambda: (root / "bus").exists())
        status()
        first = owner()

        # Introspect alone must reset the deadline.
        for _ in range(7):
            time.sleep(0.5)
            call(NAME, OBJ, BUS + ".Introspectable.Introspect")
            assert owner() == first, "idle exit during client activity"
        until(lambda: not owned(), seconds=8)

        status()
        assert owner() != first, "D-Bus failed to reactivate a new instance"
        until(lambda: not owned(), seconds=8)

        persistent = subprocess.Popen(
            [BIN, "--idle-timeout=0", "--no-desktop-companion"], env=env)
        until(owned)
        second = owner()
        time.sleep(4)
        assert persistent.poll() is None and owner() == second
        persistent.terminate()
        assert persistent.wait(timeout=8) == 0
        until(lambda: not owned())
    finally:
        if persistent is not None and persistent.poll() is None:
            persistent.kill()
            persistent.wait(timeout=5)
        try:
            if owned():
                result = bus_call("GetConnectionUnixProcessID", NAME)
                match = re.fullmatch(r"\(uint32 (\d+),\)", result)
                if match:
                    os.kill(int(match.group(1)), signal.SIGTERM)
                    until(lambda: not owned(), seconds=5)
        except (subprocess.SubprocessError, ProcessLookupError, AssertionError):
            pass
        bus.terminate()
        try:
            bus.wait(timeout=5)
        except subprocess.TimeoutExpired:
            bus.kill()
            bus.wait()
print("PASS: idle exit, activity reset, D-Bus reactivation, persistent mode")
