#!/usr/bin/env python3
import importlib.util
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location("n0rec_romtool", ROOT / "tools" / "n0rec_romtool.py")
romtool = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(romtool)


class RomToolTests(unittest.TestCase):
    def test_ips_roundtrip_modified_bytes(self):
        original = bytes(range(256)) * 4
        changed = bytearray(original)
        changed[12:17] = b"HELLO"
        changed[300] = 0xFE
        patch = romtool.make_ips(original, bytes(changed))
        self.assertEqual(romtool.apply_ips(original, patch), bytes(changed))

    def test_ips_roundtrip_growth_and_truncation(self):
        original = b"abcdefghij"
        grown = original + b"klmnop"
        self.assertEqual(romtool.apply_ips(original, romtool.make_ips(original, grown)), grown)
        shortened = original[:6]
        self.assertEqual(romtool.apply_ips(original, romtool.make_ips(original, shortened)), shortened)

    def test_gb_checksum_recalculation(self):
        image = bytearray(0x8000)
        image[0x134:0x13F] = b"CAMERATEST1"
        image[0x143] = 0x80
        image[0x147] = 0xFC
        image[0x148] = 0
        image[0x149] = 0
        romtool.fix_gb_checksums(image)
        info = romtool.gb_header(image)
        self.assertEqual(info["title"], "CAMERATEST1")
        self.assertTrue(info["has_camera_hardware"])
        self.assertTrue(info["header_checksum"]["valid"])
        self.assertTrue(info["global_checksum"]["valid"])

    def test_nes_header(self):
        image = bytearray(16 + 32768 + 8192)
        image[:4] = b"NES\x1a"
        image[4] = 2
        image[5] = 1
        info = romtool.nes_header(image)
        self.assertEqual(info["mapper"], 0)
        self.assertEqual(info["prg_rom_bytes"], 32768)
        self.assertEqual(info["chr_rom_bytes"], 8192)
        self.assertTrue(info["size_matches_header"])


if __name__ == "__main__":
    unittest.main()
