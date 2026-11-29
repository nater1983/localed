# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise SlackBuild staging with a mock Meson, never package or install."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

source_script = Path(__file__).resolve().parents[1] / "localed.SlackBuild"
subprocess.run(["bash", "-n", str(source_script)], check=True)

with tempfile.TemporaryDirectory(prefix="localed-slackbuild-") as tmp:
    root = Path(tmp)
    source = root / "source with spaces"
    shared = root / "shared tmp"
    output = root / "package output"
    mock = root / "mock commands"
    for directory in (source, shared, mock):
        directory.mkdir()
    script = source / "localed.SlackBuild"
    shutil.copyfile(source_script, script)
    (source / "marker").write_text("source", encoding="utf-8")
    for name in (".git", "build-security", "meson-build"):
        (source / name).mkdir()
    sentinel = shared / "unrelated-package"
    sentinel.mkdir()
    (sentinel / "keep").write_text("untouched", encoding="utf-8")
    # Avoid requiring root; stop immediately after isolated staging.
    for name, body in {
        "chown": "exit 0",
        "meson": 'test -f ../marker || exit 90\n'
                 'for d in .git build-security; do test ! -e "../$d" || exit 91; done\n'
                 'echo "mock Meson reached"\nexit 73',
    }.items():
        command = mock / name
        command.write_text("#!/bin/bash\n" + body + "\n", encoding="utf-8")
        command.chmod(0o755)
    env = os.environ.copy()
    for key in ("PRINT_PACKAGE_NAME", "VERSION", "BUILD", "TAG", "PKGTYPE"):
        env.pop(key, None)
    env.update(PATH=str(mock) + os.pathsep + env["PATH"],
               TMP=str(shared), OUTPUT=str(output), ARCH="x86_64")

    def run(**overrides):
        return subprocess.run(["bash", str(script)], env={**env, **overrides},
                              capture_output=True, text=True, timeout=20)

    result = run(PRINT_PACKAGE_NAME="1")
    assert result.returncode == 0, result.stderr
    assert result.stdout.strip() == "localed-0.2.3-x86_64-1rdlnx.txz"

    alias = root / "root-alias"
    alias.symlink_to("/")
    # Mock Meson prevents packaging even if the rejection guard regresses.
    # Do not actually run against / unless the source contains the guard.
    assert 'TMP=$(realpath -m -- "$TMP")' in script.read_text()
    assert '/) echo "TMP must not resolve to /"' in script.read_text()
    result = run(TMP=str(alias))
    assert result.returncode != 0 and "TMP must not resolve to /" in result.stderr
    result = run(TMP=str(source / "nested"))
    assert result.returncode != 0 and "outside the source tree" in result.stderr

    result = run()
    assert result.returncode != 0 and "mock Meson reached" in result.stdout, result
    assert (sentinel / "keep").read_text() == "untouched"
    assert set(shared.iterdir()) == {sentinel}
    assert output.is_dir()
    assert (source / "marker").is_file()

print("SlackBuild syntax, package naming, root rejection, private staging and shared TMP preservation verified.")
