#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Verify that a DESTDIR installation contains the native localectl client."""
import os
import pathlib
import stat
import subprocess
import sys


def output(binary, option):
    result = subprocess.run(
        [str(binary), option], env=dict(os.environ, LC_ALL="C"),
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=15,
        check=False,
    )
    assert result.returncode == 0, (binary, result.returncode, result.stderr)
    assert not result.stderr, result.stderr
    return result.stdout


def main():
    built, installed = map(pathlib.Path, sys.argv[1:])
    assert installed.is_file() and not installed.is_symlink(), installed
    mode = installed.stat().st_mode
    assert stat.S_ISREG(mode), installed
    assert stat.S_IMODE(mode) == 0o755, oct(mode)
    with installed.open("rb") as stream:
        assert stream.read(4) == b"\x7fELF", "installed localectl is not ELF"
    assert output(installed, "--version") == output(built, "--version")
    help_text = output(installed, "--help")
    for command in (b"status", b"list-locales", b"set-locale",
                    b"unset-locale", b"list-keymaps", b"set-keymap",
                    b"set-x11-keymap", b"list-x11-keymap-models",
                    b"list-x11-keymap-layouts", b"list-x11-keymap-variants",
                    b"list-x11-keymap-options"):
        assert command in help_text, command
    assert b"development client" not in help_text
    print("PASS: installed native localectl ELF, permissions, version and help")


if __name__ == "__main__":
    main()
