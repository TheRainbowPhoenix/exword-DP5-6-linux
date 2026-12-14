"""Host-only checks for the installed layout and exact console evidence."""
import tempfile
import unittest
from pathlib import Path
from exqlem_package import install, KEY1, KEY2
from exqlem_boot import (decode_vram, font_map, WIDTH, HEIGHT, MARKER,
                         MACHINE, userspace_ready, shell_command_completed,
                         TEXT_HEADER, TEXT_BYTES, decode_text_cells,
                         COMPILER_MARKER, HELLO_OUTPUT, C_EXAMPLES, compiler_completed,
                         JAVA_MARKER, JAVA_OUTPUT, java_completed)


class TestInstalledLayout(unittest.TestCase):
    def test_install_encrypts_metadata_and_registers(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source, overlay, package = [root / n for n in ("source", "overlay", "package")]
            source.mkdir()
            package.mkdir()
            (source / "admini.inf").write_bytes(b"")
            html = b"<html>\r\n<head>\r\n<title>DP5LP</title>\r\n"
            (package / "diction.htm").write_bytes(html)
            (package / "dp5ld.d01").write_bytes(b"CASIODICPLUGIN10dp5ld\0" + bytes(150))
            (package / "dp5kern.bin").write_bytes(bytes(4096))
            result = install(source, overlay, package)
            self.assertEqual(result["ids"], ["DP5LP"])
            row = (overlay / "admini.inf").read_bytes()
            self.assertEqual(len(row), 180)
            self.assertEqual(row[:5], b"DP5LP")
            self.assertEqual(row[32:48], KEY1)
            self.assertEqual(row[48:53], b"DP5LP")
            content = overlay / "DP5LP/_CONTENT"
            encrypted = (content / "diction.htm").read_bytes()
            self.assertEqual(bytes(v ^ KEY2[i % 16] for i, v in enumerate(encrypted)), html)
            self.assertTrue((overlay / "DP5LP/_USER").is_dir())
            self.assertEqual((source / "admini.inf").read_bytes(), b"")

    def test_exact_console_marker(self):
        glyphs = font_map()
        raw = bytearray(WIDTH * HEIGHT * 2)
        for i, char in enumerate(MARKER):
            for y, row in enumerate(glyphs[char]):
                for x in range(8):
                    if row & (0x80 >> x):
                        offset = (y * WIDTH + i*8 + x) * 2
                        raw[offset:offset+2] = b"\xff\xff"
        self.assertIn(MARKER, decode_vram(raw, glyphs))
        raw[0:2] = b"\xf8\x00"
        self.assertNotIn(MARKER, decode_vram(raw, glyphs))

    def test_userspace_requires_new_machine_and_marker(self):
        old = "Run /init as init process\nsh4al-dspeb\n/init: line 16: [: not found\n# "
        self.assertFalse(userspace_ready(old))
        self.assertFalse(userspace_ready(MARKER + "\n# "))
        self.assertFalse(userspace_ready(MACHINE + "\n" + MARKER))
        good = MACHINE + "\n" + MARKER + "\n# "
        self.assertTrue(userspace_ready(good))
        self.assertTrue(userspace_ready(good + "[  255.030000] random: crng init done"))
        self.assertFalse(userspace_ready(good + "\nEXQLEM USERSPACE CHECK FAILED"))

    def test_compiler_requires_real_output_and_marker(self):
        self.assertFalse(compiler_completed(COMPILER_MARKER))
        self.assertFalse(compiler_completed(HELLO_OUTPUT))
        good = "\n".join((HELLO_OUTPUT, COMPILER_MARKER, *C_EXAMPLES))
        self.assertFalse(compiler_completed(HELLO_OUTPUT + "\n" + COMPILER_MARKER))
        self.assertTrue(compiler_completed(good))
        self.assertFalse(compiler_completed(good + "\nSH4CC NATIVE CHECK FAILED"))

    def test_java_requires_real_output_and_marker(self):
        self.assertFalse(java_completed(JAVA_MARKER))
        self.assertFalse(java_completed(JAVA_OUTPUT))
        self.assertTrue(java_completed(JAVA_OUTPUT + "\n" + JAVA_MARKER))
        self.assertFalse(java_completed(JAVA_OUTPUT + "\n" + JAVA_MARKER +
                                        "\nSH4JC JVM NATIVE CHECK FAILED"))

    def test_shell_requires_echo_and_output(self):
        self.assertFalse(shell_command_completed("# echo exqlem\n#"))
        self.assertFalse(shell_command_completed("exqlem\n#"))
        self.assertTrue(shell_command_completed("# echo exqlem\nexqlem\n#"))

    def test_compact_console_cells(self):
        cols = WIDTH // 8
        rows = HEIGHT // 8
        cells = bytearray(b" " * (cols * rows))
        cells[:len(MARKER)] = MARKER.encode()
        cells[cols:cols+len(MACHINE)] = MACHINE.encode()
        cells[cols*2:cols*2+2] = b"# "
        raw = TEXT_HEADER + cells
        self.assertEqual(len(raw), TEXT_BYTES)
        self.assertTrue(userspace_ready(decode_text_cells(raw)))
        self.assertEqual(decode_text_cells(bytes(TEXT_BYTES)), "")
        with self.assertRaises(ValueError):
            decode_text_cells(raw[:-1])

    def test_truncated_vram_rejected(self):
        with self.assertRaises(ValueError):
            decode_vram(b"", font_map())


if __name__ == "__main__":
    unittest.main()
