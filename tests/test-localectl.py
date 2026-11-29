# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise the Bash localectl with mock gdbus and locale commands."""
import json
import os
from pathlib import Path
import subprocess
import tempfile

script = Path(__file__).resolve().parents[1] / "slack" / "localectl"
subprocess.run(["bash", "-n", str(script)], check=True)
with tempfile.TemporaryDirectory(prefix="localectl-test-") as tmp:
    root = Path(tmp)
    log = root / "calls"
    mock = root / "gdbus"
    mock.write_text("""#!/usr/bin/env python3
import json, os, sys
args = sys.argv[1:]
method = args[args.index('--method') + 1]
if method.endswith('.Get'):
    prop = args[-1]
    if prop == os.environ.get('FAIL_PROPERTY'):
        sys.exit(1)
    values = {'VConsoleKeymap': 'us', 'VConsoleKeymapToggle': '',
              'X11Layout': 'us,es', 'X11Model': 'pc105',
              'X11Variant': ',nodeadkeys,', 'X11Options': 'grp:alt_shift_toggle,compose:ralt'}
    if prop == 'Locale':
        print("(<['LANG=en_US.UTF-8', 'LANGUAGE=en,es']>,)")
    else:
        print("(<'" + values[prop] + "'>,)")
else:
    with open(os.environ['CALL_LOG'], 'a') as f:
        f.write(json.dumps(args[args.index('--method') + 1:]) + '\\n')
    print('()')
""", encoding="utf-8")
    mock.chmod(0o755)
    locale = root / "locale"
    locale.write_text("#!/bin/bash\nprintf '%s\\n' C en_US.utf8 es_ES.utf8\n")
    locale.chmod(0o755)
    env = dict(os.environ, PATH=str(root) + os.pathsep + os.environ["PATH"],
               CALL_LOG=str(log), FAIL_PROPERTY="")

    def run(*args, **overrides):
        return subprocess.run(["bash", str(script), "--no-pager", *args],
                              env={**env, **overrides}, capture_output=True,
                              text=True, timeout=10)

    def calls():
        return [json.loads(line) for line in log.read_text().splitlines()] if log.exists() else []

    status = run("status")
    assert status.returncode == 0, status.stderr
    assert "LANG=en_US.UTF-8 LANGUAGE=en,es" in status.stdout
    assert "X11 Layout: us,es" in status.stdout
    assert "X11 Variant: ,nodeadkeys," in status.stdout
    assert "X11 Options: grp:alt_shift_toggle,compose:ralt" in status.stdout
    assert run().returncode == 0
    assert run("list-locales", "--help").stdout == ""
    assert run("list-locales", "[").stdout == ""
    assert run("list-locales", "en_US").stdout.strip() == "en_US.utf8"

    assert run("set-keymap", "us").returncode == 0
    assert calls()[-1] == ["org.freedesktop.locale1.SetVConsoleKeyboard", "us", "", "true", "true"]
    assert run("set-x11-keymap", "us,es").returncode == 0
    assert calls()[-1] == ["org.freedesktop.locale1.SetX11Keyboard", "us,es",
                          "pc105", ",nodeadkeys,", "grp:alt_shift_toggle,compose:ralt",
                          "true", "true"]
    assert run("set-x11-keymap", "us", "", "", "").returncode == 0
    assert calls()[-1][2:5] == ["", "", ""]
    assert run("set-locale", "LANG=C").returncode == 0
    assert calls()[-1] == ["org.freedesktop.locale1.SetLocale", "['LANG=C']", "true"]
    before = calls()
    assert run("set-x11-keymap", "us", FAIL_PROPERTY="X11Variant").returncode != 0
    assert run("set-keymap", "invalid keymap!").returncode != 0
    assert run("set-keymap", "a" * 257).returncode != 0
    assert calls() == before

print("localectl status, literal filters, keyboard validation and fail-closed property reads verified.")
