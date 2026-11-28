"""Check the shared protocol and GNOME MRU behavior without a live desktop."""
import os
import pathlib
import select
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

env = dict(os.environ, G_MESSAGES_DEBUG="all", GSETTINGS_BACKEND="memory")
expected = "(['us'], [''], @as [], 'us', '')"

if sys.argv[1] == "protocol":
    result = subprocess.run([sys.argv[2]], env=env, capture_output=True,
                            text=True, timeout=10, check=True)
    assert result.stdout == expected + "\n", result
    for message in ("legacy debug diagnostic", "structured diagnostic",
                    "ordinary GLib stdout", "ordinary stdio stdout"):
        assert message in result.stderr, result
else:
    cases = [
        ("[('xkb', 'us')]", "[('xkb', 'cn'), ('xkb', 'us'), ('xkb', 'es')]",
         expected),
        ("[('xkb', 'us+dvorak'), ('xkb', 'us')]", "[('xkb', 'us+intl'), ('xkb', 'us+dvorak')]",
         "(['us', 'us'], ['dvorak', ''], @as [], 'us', 'dvorak')"),
        ("[('xkb', 'us')]", "[('xkb', 'cn')]",
         "(['us'], [''], @as [], '', '')"),
        ("[('ibus', 'libpinyin'), ('xkb', 'us')]", "[('ibus', 'libpinyin'), ('xkb', 'us')]",
         expected),
        ("[('xkb', 'us')]", "[]", "(['us'], [''], @as [], '', '')"),
        ("[]", "[('xkb', 'us')]", "(@as [], @as [], @as [], '', '')"),
    ]
    for sources, mru, snapshot in cases:
        with tempfile.TemporaryDirectory() as tmp:
            root = ET.Element("schemalist")
            schema = ET.SubElement(root, "schema",
                                   id="org.gnome.desktop.input-sources",
                                   path="/org/gnome/desktop/input-sources/")
            for name, kind, value in (("sources", "a(ss)", sources),
                                      ("mru-sources", "a(ss)", mru),
                                      ("xkb-options", "as", "[]")):
                key = ET.SubElement(schema, "key", name=name, type=kind)
                ET.SubElement(key, "default").text = value
            ET.ElementTree(root).write(pathlib.Path(tmp) / "test.gschema.xml",
                                       encoding="utf-8")
            subprocess.run([sys.argv[3], "--strict", tmp], check=True, timeout=5)
            with tempfile.TemporaryFile() as diagnostics:
                with subprocess.Popen([sys.argv[2]],
                                      env=dict(env, GSETTINGS_SCHEMA_DIR=tmp),
                                      stdout=subprocess.PIPE, stderr=diagnostics) as child:
                    try:
                        ready, _, _ = select.select([child.stdout], [], [], 5)
                        assert ready, "helper did not emit a snapshot"
                        line = child.stdout.readline().decode().rstrip("\n")
                        assert line == snapshot, (sources, mru, line, snapshot)
                    finally:
                        child.terminate()
                        remaining, _ = child.communicate(timeout=5)
                    assert not remaining, remaining
