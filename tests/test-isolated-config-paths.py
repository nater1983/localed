#!/usr/bin/env python3
"""Verify test builds keep managed configuration paths inside the build tree."""

from pathlib import Path
import re
import sys


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test-isolated-config-paths.py BUILD_ROOT", file=sys.stderr)
        return 2

    build_root = Path(sys.argv[1]).resolve()
    config_path = build_root / "config.h"
    if not config_path.is_file():
        print(f"missing generated configuration header: {config_path}", file=sys.stderr)
        return 1

    config = config_path.read_text(encoding="utf-8")
    expected_dir = (build_root / "test-config").resolve()
    if not (expected_dir / ".keep").is_file():
        print(f"missing isolated test directory: {expected_dir}", file=sys.stderr)
        return 1

    macros = (
        "RCL_LANG_SH_FILE",
        "RCL_LANG_CSH_FILE",
        "RCL_RC_KEYMAP_FILE",
        "RCL_RC_KEYMAP_TOGGLE_FILE",
        "RCL_X11_KEYBOARD_FILE",
    )

    for macro in macros:
        match = re.search(
            rf'^#define\s+{re.escape(macro)}\s+"([^"]*)",
            config,
            re.MULTILINE,
        )
        if match is None:
            print(f"missing {macro} in {config_path}", file=sys.stderr)
            return 1

        configured_path = Path(match.group(1)).resolve()
        if configured_path.parent != expected_dir:
            print(
                f"{macro} escapes isolated test directory: {configured_path}",
                file=sys.stderr,
            )
            return 1

    print("all managed configuration paths are isolated under test-config")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
,
            config,
            re.MULTILINE,
        )
        if match is None:
            print(f"missing {macro} in {config_path}", file=sys.stderr)
            return 1

        configured_path = Path(match.group(1)).resolve()
        if configured_path.parent != expected_dir:
            print(
                f"{macro} escapes isolated test directory: {configured_path}",
                file=sys.stderr,
            )
            return 1

    print("all managed configuration paths are isolated under test-config")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
