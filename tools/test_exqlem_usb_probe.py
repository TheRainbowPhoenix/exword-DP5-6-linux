"""The shipped storage CGI uses live uname and procfs, without subprocesses."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]

class UsbProbeTest(unittest.TestCase):
    def test_native_cgi(self):
        with tempfile.TemporaryDirectory() as tmp:
            executable = Path(tmp) / "probe"
            subprocess.run(["cc", "-Wall", "-Wextra", "-Werror", "-Os",
                            str(ROOT / "linux/rootfs-dp5/usb-probe.c"),
                            "-o", str(executable)], check=True)
            result = subprocess.run([str(executable)],
                env=dict(os.environ, QUERY_STRING="native-proof-73"),
                check=True, capture_output=True, text=True)
            lines = result.stdout.splitlines()
            self.assertIn("Content-Type: text/plain", lines)
            self.assertIn("DP5 USB HTTP", lines)
            self.assertIn("nonce=native-proof-73", lines)
            self.assertIn("machine=" + os.uname().machine, lines)
            self.assertTrue(any(l.strip().startswith("lo:") for l in lines))

if __name__ == "__main__":
    unittest.main()
