"""Tests of tools/make_fonts.py that need no Pillow: the 2-bit packing, the
file written from the test font read back, and broken files refused."""

import os
import struct
import tempfile
import unittest
import zlib

import make_fonts as mf

TEST_FONT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tests", "data",
                         "font2", "test.txt")


class Packing(unittest.TestCase):
    def test_rows_round_trip(self):
        for width in (1, 4, 5, 8, 10, 16, 31):
            levels = [(x * 7 + y * 3) % 4 for y in range(3) for x in range(width)]
            raw = mf.pack_rows(levels, width, 3)
            self.assertEqual(len(raw), mf.row_bytes(width) * 3)
            self.assertEqual(mf.unpack_rows(raw, width, 3), levels)

    def test_leftmost_pixel_in_high_bits(self):
        self.assertEqual(mf.pack_rows([3, 0, 1, 2, 3], 5, 1), bytes([0xC6, 0xC0]))

    def test_levels_by_reflectance(self):
        self.assertEqual(mf.LEVELS[0], 0)
        self.assertEqual(mf.LEVELS[255], 3)
        self.assertEqual(mf.LEVELS, sorted(mf.LEVELS))
        self.assertEqual(sorted(set(mf.LEVELS)), [0, 1, 2, 3])


class File(unittest.TestCase):
    def setUp(self):
        self.faces = mf.read_text_font(TEST_FONT)
        self.data = mf.write_file(self.faces, "A test.\n")

    def test_reads_back(self):
        notice, faces = mf.read_file(self.data)
        self.assertEqual(notice, "A test.\n")
        self.assertEqual([(f["cell_w"], f["cell_h"], f["weight"]) for f in faces],
                         [(4, 8, 0), (4, 8, 1), (5, 10, 0), (8, 16, 0), (10, 20, 0)])
        for src, got in zip(self.faces, faces):
            want = dict(src["half"])
            want.update(src["full"])
            self.assertEqual(got["glyphs"], want)

    def test_text_glyph(self):
        _, faces = mf.read_file(self.data)
        cells, raw = faces[0]["glyphs"][0x41]
        self.assertEqual(cells, 1)
        self.assertEqual(mf.unpack_rows(raw, 4, 8)[:8], [0, 2, 2, 0, 2, 1, 1, 2])
        self.assertEqual(faces[2]["glyphs"][0x6F22][0], 2)

    def test_notice_ends_in_zero(self):
        _, _, _, _, _, off, length, _, _ = mf.HEADER.unpack_from(self.data)
        self.assertEqual(self.data[off:off + length], b"A test.\n")
        self.assertEqual(self.data[off + length], 0)

    def test_notice_refused_with_brace_or_zero(self):
        for bad in ("a {link|x}", "a\0b"):
            with self.assertRaises(ValueError):
                mf.write_file(self.faces, bad)

    def test_licence_paragraphs_on_one_line(self):
        import tempfile
        with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False) as f:
            f.write("Title line\n\n---\nA TITLE\n---\n\nHEADING\nFirst paragraph,\n"
                    "  wrapped here.\n\n\n2) Second.\n")
        try:
            self.assertEqual(mf.licence_text(f.name),
                             "Title line\n\n---\nA TITLE\n---\n\nHEADING\n"
                             "First paragraph, wrapped here.\n\n2) Second.\n")
        finally:
            os.unlink(f.name)

    def test_sections_aligned(self):
        _, _, n, size, _, notice_off, _, faces_off, _ = mf.HEADER.unpack_from(self.data)
        self.assertEqual(size, len(self.data))
        self.assertEqual(size % 4, 0)
        self.assertEqual(faces_off % 4, 0)
        for i in range(n):
            rec = mf.FACE.unpack_from(self.data, faces_off + mf.FACE.size * i)
            for off in rec[7:11]:
                self.assertEqual(off % 4, 0)

    def refused(self, data, why):
        with self.assertRaises((ValueError, struct.error, zlib.error)) as cm:
            mf.read_file(data)
        self.assertIn(why, str(cm.exception))

    def test_broken_files_refused(self):
        self.refused(self.data[:20], "shorter")
        self.refused(b"E2SX" + self.data[4:], "not a fonts file")
        self.refused(self.data + b"\0\0\0\0", "header says")
        flipped = bytearray(self.data)
        flipped[-1] ^= 1
        self.refused(bytes(flipped), "CRC")

    def test_command_line(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = os.path.join(tmp, "f.bin")
            import subprocess
            import sys
            here = os.path.dirname(os.path.abspath(__file__))
            subprocess.run([sys.executable, os.path.join(here, "make_fonts.py"), "--text",
                            TEST_FONT, "-o", out], check=True, stdout=subprocess.DEVNULL)
            got = subprocess.run([sys.executable, os.path.join(here, "make_fonts.py"), "--check",
                                  out], check=True, capture_output=True, text=True).stdout
            self.assertIn("every glyph inflates to its cells", got)


if __name__ == "__main__":
    unittest.main()
