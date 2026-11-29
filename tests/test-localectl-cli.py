#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Run the staged localectl, never the installed client or host system bus."""

import errno
import fcntl
import os
import pty
import select
import signal
import struct
import subprocess
import sys
import tempfile
import termios
import time


def run(binary, arguments, env):
    return subprocess.run([binary, *arguments], env=env,
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                          timeout=10, check=False)


def assert_success(result):
    assert result.returncode == 0, (result.returncode, result.stderr)
    assert not result.stderr, result.stderr


def reject(binary, args, env):
    expected, *arguments = args
    result = run(binary, arguments, env)
    assert result.returncode == 1, (arguments, result.returncode, result.stderr)
    assert not result.stdout, result.stdout
    assert expected.encode() in result.stderr, (arguments, result.stderr)
    assert b"Sanitizer" not in result.stderr and b"runtime error:" not in result.stderr, result.stderr


def terminal_run(binary, arguments, env, interactive):
    master, slave = pty.openpty()
    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 8, 80, 0, 0))

    def setup_terminal():
        os.setsid()
        fcntl.ioctl(0, termios.TIOCSCTTY, 0)

    process = None
    output = bytearray()
    sent_quit = False
    try:
        process = subprocess.Popen([binary, *arguments], stdin=slave,
                                   stdout=slave, stderr=slave, env=env,
                                   preexec_fn=setup_terminal)
        os.close(slave)
        slave = -1
        deadline = time.monotonic() + 10
        while time.monotonic() < deadline:
            ready, _, _ = select.select([master], [], [], 0.1)
            if ready:
                try:
                    chunk = os.read(master, 65536)
                except OSError as error:
                    if error.errno != errno.EIO:
                        raise
                    break
                if not chunk:
                    break
                output.extend(chunk)
            if interactive and not sent_quit and b"\r\n" in output:
                # Wait for output to settle, then quit a real interactive pager.
                if not ready and process.poll() is None:
                    os.write(master, b"q")
                    sent_quit = True
        else:
            raise AssertionError("terminal command timed out")

        assert process.wait(timeout=2) == 0, bytes(output)
        assert b"Sanitizer" not in output and b"runtime error:" not in output, bytes(output)
        if interactive:
            assert sent_quit, "expected pager to remain active until q"
        return bytes(output)
    finally:
        if process is not None and process.poll() is None:
            try:
                os.killpg(process.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            process.wait(timeout=2)
        os.close(master)
        if slave >= 0:
            os.close(slave)


def pager(binary, env, root):
    # The same list is used for every path so comparisons do not depend on
    # the distribution's specific installed locales or XKB definitions.
    command = ["list-x11-keymap-options"]
    marker = os.path.join(root, "unexpected-pager")
    fake = os.path.join(root, "fake-pager")
    with open(fake, "w", encoding="utf-8") as stream:
        stream.write("#!/bin/sh\n: > " + marker + "\nexit 97\n")
    os.chmod(fake, 0o700)
    env.update({
        "TERM": "xterm",
        "PAGER": fake,
        "SYSTEMD_PAGER": fake,
        "LESS": "-E",
        "LESSOPEN": "|" + fake + " %s",
        "LESSSECURE": "0",
        "LESSSECURE_ALLOW": "all",
    })

    direct = run(binary, ["--no-pager", *command], env)
    assert_success(direct)
    assert len(direct.stdout.splitlines()) > 8, "need enough XKB options for paging"
    redirected = run(binary, command, env)
    assert_success(redirected)
    assert redirected.stdout == direct.stdout
    tty_direct = terminal_run(binary, ["--no-pager", *command], env, False)
    assert tty_direct.replace(b"\r\n", b"\n") == direct.stdout
    dumb = terminal_run(binary, command, dict(env, TERM="dumb"), False)
    assert dumb.replace(b"\r\n", b"\n") == direct.stdout

    if not os.path.exists("/usr/bin/less"):
        fallback = terminal_run(binary, command, env, False)
        assert fallback.replace(b"\r\n", b"\n") == direct.stdout
        print("less absent: verified direct-output fallback")
    else:
        paged = terminal_run(binary, command, env, True)
        assert direct.stdout.splitlines()[0] in paged
        assert direct.stdout.splitlines()[-1] not in paged
    assert not os.path.exists(marker), "untrusted pager command executed"


def main():
    binary, mode, *args = sys.argv[1:]
    assert os.path.isabs(binary), binary
    with tempfile.TemporaryDirectory(prefix="localectl-cli-") as root:
        env = dict(os.environ, LC_ALL="C",
                   DBUS_SYSTEM_BUS_ADDRESS="unix:path=" + os.path.join(root, "no-bus"))
        if mode == "reject":
            reject(binary, args, env)
        elif mode == "pager":
            pager(binary, env, root)
        else:
            raise AssertionError("unknown test mode: " + mode)


if __name__ == "__main__":
    main()
