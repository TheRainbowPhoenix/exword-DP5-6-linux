"""Host-only regression for the real USB/IP import readiness predicate."""
import unittest
import subprocess
from unittest.mock import Mock, patch

from exqlem_usbnet import wait_usbip_import, wait_desktop_http


EMPTY = "Imported USB devices\n====================\n"
IMPORTED = EMPTY + (
    "Port 00: <Port in Use> at High Speed(480Mbps)\n"
    "       1-1 -> usbip://127.0.0.1:3240/1-1\n"
)


class TestUSBIPHost(unittest.TestCase):
    @patch("exqlem_usbnet.time.sleep")
    def test_transient_sysfs_failure_and_empty_status(self, sleep):
        run = Mock(side_effect=[
            RuntimeError("usbip: error: open vhci_driver (is vhci_hcd loaded?)\n"
                         "usbip: error: list imported devices"),
            EMPTY, IMPORTED,
        ])
        self.assertEqual(wait_usbip_import(run, "/usbip"), IMPORTED)
        self.assertEqual(run.call_count, 3)
        self.assertEqual(sleep.call_count, 2)
        for call in run.call_args_list:
            self.assertEqual(call.args, ("sudo", "/usbip", "port"))

    def test_wrong_device_not_accepted(self):
        run = Mock(return_value=IMPORTED.replace("/1-1", "/1-10"))
        with self.assertRaisesRegex(RuntimeError, "import did not settle"):
            wait_usbip_import(run, "/usbip", timeout=0)

    def test_persistent_missing_driver_fails(self):
        run = Mock(side_effect=RuntimeError("open vhci_driver"))
        with self.assertRaisesRegex(RuntimeError, "import did not settle"):
            wait_usbip_import(run, "/usbip", timeout=0)

    def test_unrelated_error_not_retried(self):
        run = Mock(side_effect=RuntimeError("permission denied"))
        with self.assertRaisesRegex(RuntimeError, "permission denied"):
            wait_usbip_import(run, "/usbip")
        self.assertEqual(run.call_count, 1)


class TestDesktopHTTP(unittest.TestCase):
    @patch("exqlem_usbnet.time.sleep")
    def test_retry_timeout_and_wrong_body_then_exact_nonce(self, sleep):
        proc = Mock()
        proc.poll.return_value = None
        payload = "DP5-JS-test\n"
        run = Mock(side_effect=[subprocess.TimeoutExpired("curl", 5),
                                "wrong\n", payload])
        prefix = ("sudo", "ip", "netns", "exec", "test")
        wait_desktop_http(run, prefix, proc, payload)
        self.assertEqual(run.call_count, 3)
        for call in run.call_args_list:
            self.assertEqual(call.args[:5], prefix)
            self.assertIn("--noproxy", call.args)
            self.assertIn("*", call.args)
            self.assertIn("--max-time", call.args)

    def test_wrong_nonce_fails(self):
        proc = Mock()
        proc.poll.return_value = None
        with self.assertRaisesRegex(RuntimeError, "unexpected HTTP response"):
            wait_desktop_http(Mock(return_value="wrong"), (), proc, "right", timeout=0)

    def test_dead_server_fails_without_request(self):
        proc = Mock()
        proc.poll.return_value = 1
        proc.returncode = 1
        run = Mock()
        with self.assertRaisesRegex(RuntimeError, "server exited"):
            wait_desktop_http(run, (), proc, "right")
        run.assert_not_called()


if __name__ == "__main__":
    unittest.main()
