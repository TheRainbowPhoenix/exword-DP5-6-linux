"""Regression tests for the disposable SH swap fixture and write boundaries."""
import struct
import unittest
from mk_dp5_sd_fixture import create, swap_extent, SWAP_BYTES, SWAP_PAGE
from verify_dp5_sd_persist import check_writable_extents
from check_dp5_kernel_sections import report


def fat():
    v = bytearray(512*16)
    v[510:512] = b"\x55\xaa"
    return v


def swap_image():
    v = bytearray(SWAP_BYTES)
    struct.pack_into(">III", v, 1024, 1, SWAP_BYTES//SWAP_PAGE-1, 0)
    v[SWAP_PAGE-10:SWAP_PAGE] = b"SWAPSPACE2"
    return v


class TestSwap(unittest.TestCase):
    def test_explicit_third_partition(self):
        image = create(fat(), fat(), swap_image())
        begin, end = swap_extent(image)
        self.assertEqual(end-begin, SWAP_BYTES)
        self.assertEqual(image[482], 0x82)
        self.assertEqual(begin % (1024*1024), 0)

    def test_bad_swap_rejected(self):
        v = swap_image()
        struct.pack_into("<III", v, 1024, 1, SWAP_BYTES//SWAP_PAGE-1, 0)
        with self.assertRaises(ValueError):
            create(fat(), fat(), v)
        with self.assertRaises(ValueError):
            create(fat(), None, swap_image())

    def test_write_boundaries(self):
        old = create(fat(), fat(), swap_image())
        data_start, data_count = struct.unpack_from("<II", old, 470)
        begin, end = swap_extent(old)
        new = bytearray(old)
        new[begin+SWAP_PAGE] ^= 1
        check_writable_extents(old,new,data_start,data_count,True)
        with self.assertRaises(AssertionError):
            check_writable_extents(old,new,data_start,data_count,False)
        for offset in (0, 2048*512, begin, begin+SWAP_PAGE-1):
            new[offset] ^= 1
            with self.assertRaises(AssertionError):
                check_writable_extents(old,new,data_start,data_count,True)
            new[offset] ^= 1

    def test_linker_layout_guard(self):
        s = {"_text":0x8c001000, "empty_zero_page":0x8c001000,
             "_stext":0x8c002000, "_etext":0x8c100000,
             "vbr_base":0x8c003000, "handle_interrupt":0x8c003600,
             "__machvec_start":0x8c111000, "mv_dp5":0x8c111000,
             "__machvec_end":0x8c111020, "__init_begin":0x8c110000,
             "__init_end":0x8c120000, "_end":0x8c130000}
        self.assertTrue(report(s,1,0)["linker_gc"])
        s["handle_interrupt"] += 2
        with self.assertRaises(AssertionError):
            report(s,1,0)


if __name__ == "__main__":
    unittest.main()
