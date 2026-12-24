#!/usr/bin/env python3
"""Tests für clang_tidy_lauf.py mit einem Platzhalter statt clang-tidy (CI, „Werkzeuge testen“)."""

import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

TOOL = Path(__file__).with_name("clang_tidy_lauf.py")

# Verhält sich nach dem Namen der Datei: bekannt.cpp stürzt in der bekannten Prüfung ab, solange sie
# eingeschaltet ist, neu.cpp in einer anderen, kill.cpp wird von außen beendet.
STAND_IN = f"""#!{sys.executable}
import os, signal, sys
file = os.path.basename(sys.argv[-1])
known = "bugprone-unchecked-optional-access"
def crash(check):
    print(f"Stack dump:\\n1.\\t<eof> parser at end of file\\n2.\\tASTMatcher: Processing '{{check}}' against:")
    sys.stdout.flush()
    os.kill(os.getpid(), signal.SIGKILL)
if file == "bekannt.cpp" and f"--checks=-{{known}}" not in sys.argv:
    crash(known)
if file == "neu.cpp":
    crash("bugprone-neu")
if file == "kill.cpp":
    os.kill(os.getpid(), signal.SIGKILL)
print(f"geprüft: {{file}}")
"""


class Lauf(unittest.TestCase):
    def setUp(self) -> None:
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.build = Path(folder.name)
        program = self.build / "bin" / "clang-tidy-20"
        program.parent.mkdir()
        program.write_text(STAND_IN)
        program.chmod(0o755)

    def run_tool(self, *names: str) -> tuple[int, str, str]:
        files = [str(self.build / name) for name in names]
        (self.build / "compile_commands.json").write_text(json.dumps(
            [{"file": file, "output": f"{file}.o"} for file in files]))
        log = self.build / "log"
        path = f"{self.build / 'bin'}{os.pathsep}{os.environ['PATH']}"
        run = subprocess.run([sys.executable, str(TOOL), str(self.build), str(log),
                              str(self.build)], env={**os.environ, "PATH": path},
                             capture_output=True, text=True, check=False)
        return run.returncode, run.stdout, log.read_text()

    def test_ohne_absturz(self) -> None:
        code, output, log = self.run_tool("a.cpp", "b.cpp")
        self.assertEqual(code, 0)
        self.assertNotIn("TD-106", output)
        self.assertIn("geprüft: a.cpp", log)
        self.assertIn("geprüft: b.cpp", log)

    def test_bekannter_absturz_wiederholt_ohne_die_pruefung(self) -> None:
        code, output, log = self.run_tool("a.cpp", "bekannt.cpp")
        self.assertEqual(code, 0)
        self.assertIn("ohne bugprone-unchecked-optional-access geprüft", output)
        self.assertIn("geprüft: bekannt.cpp", log)

    def test_unbekannter_absturz_ist_ein_fehler(self) -> None:
        code, output, log = self.run_tool("a.cpp", "neu.cpp")
        self.assertEqual(code, 1)
        self.assertIn("nicht geprüft (Signal 9 in bugprone-neu)", output)
        self.assertIn("geprüft: a.cpp", log)

    def test_abbruch_von_aussen_ist_ein_fehler(self) -> None:
        code, output, _ = self.run_tool("kill.cpp")
        self.assertEqual(code, 1)
        self.assertIn("nicht geprüft (Signal 9): ", output)


if __name__ == "__main__":
    unittest.main()
