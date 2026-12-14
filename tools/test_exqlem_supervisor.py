"""Run the actual DP5 PID checks before spending time on a kernel build.

The shell and kill applet must receive a numeric PID, not a literal dollar
sign. Use the runner's BusyBox when available and /bin/sh otherwise.
"""
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1] / "linux" / "rootfs-dp5"


class TestSupervisor(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        busybox = shutil.which("busybox")
        self.shell = [busybox, "ash"] if busybox else ["/bin/sh"]
        self.kill = Path(self.temp.name) / "kill"
        self.kill.symlink_to(busybox or "/bin/kill")

    def run_shell(self, script):
        return subprocess.run(
            self.shell + ["-c", script.replace("/bin/kill", str(self.kill))],
            capture_output=True, text=True, timeout=10,
        )

    def preflight(self, name):
        source = (ROOT / name).read_text().split("\nrequire_alive()", 1)[0]
        # Read the command from the shipped script, not a duplicate command
        # that could pass while the real script contains a broken PID.
        blocks = re.findall(
            r'(?m)^[ \t]*if (?:! )?/bin/kill -0 [^\n]+(?:; then)\n'
            r'[\s\S]*?^[ \t]*fi[ \t]*$', source
        )
        self.assertEqual(len(blocks), 1, name)
        self.assertIn('/bin/kill -0 "$$"', blocks[0], name)
        result = self.run_shell("set -eu\n" + blocks[0] + '\necho PREFLIGHT_OK\n')
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
        self.assertEqual(result.stderr, "")
        self.assertIn("PREFLIGHT_OK", result.stdout)
        self.assertNotIn("FAILED", result.stdout)
        return result.stdout

    def test_init_pid_check(self):
        self.assertIn("DP5 X11 SUPERVISOR PASS", self.preflight("init"))

    def test_startx_pid_check(self):
        self.preflight("startx")

    def test_child_supervision(self):
        source = (ROOT / "startx").read_text()
        function = re.search(
            r'(?m)^require_alive\(\) \{\n[\s\S]*?^\}', source
        )
        self.assertIsNotNone(function)
        # Exercise the shipped function against a real live child and a
        # child that exits 7. Only signal 0 is sent by require_alive.
        script = (
            'set -eu\nfail() { echo "$*"; exit 1; }\n'
            + function.group(0)
            + '\nsleep 2 & pid=$!\nrequire_alive live "$pid"\n'
              'wait "$pid"\n'
              '(exit 7) & pid=$!\n'
              'sleep 0.1\nrequire_alive exited "$pid"\n'
              'echo BAD\n'
        )
        result = self.run_shell(script)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertRegex(result.stdout, r'exited pid=\d+ status=7')
        self.assertNotIn("BAD", result.stdout)


if __name__ == "__main__":
    unittest.main()
