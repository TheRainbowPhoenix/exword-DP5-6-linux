"""Host-only regression for the real USB/IP import readiness predicate."""
import unittest
from unittest.mock import Mock, patch

from exqlem_usbnet import wait_usbip_import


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


if __name__ == "__main__":
    unittest.main()
