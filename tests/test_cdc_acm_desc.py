"""CDC ACM descriptor validation against kernel/qcdwc3dev.c arrays.

Parses the static descriptor byte arrays out of the C source and
checks them structurally (lengths, types, endpoint addresses,
total-length consistency).  Host-only; no hardware involved.
"""
import pathlib
import re
import unittest

SRC = pathlib.Path(__file__).resolve().parent.parent / "kernel" / "qcdwc3dev.c"


def extract_array(text, name):
    m = re.search(rf"{name}\[\d+\]\s*=\s*\{{(.*?)\}};", text, re.S)
    if not m:
        raise AssertionError(f"array {name} not found")
    body = m.group(1)
    vals = [int(x, 16) for x in re.findall(r"0x[0-9a-fA-F]+", body)]
    return bytes(vals)


class TestCdcAcmDescriptors(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.text = SRC.read_text()
        cls.dev = extract_array(cls.text, "dwc3_dev_desc")
        cls.cfg = extract_array(cls.text, "dwc3_cfg_desc")

    def test_device_descriptor(self):
        d = self.dev
        self.assertEqual(len(d), 18)
        self.assertEqual(d[0], 18)
        self.assertEqual(d[1], 1)  # DEVICE
        self.assertEqual(d[4:7], bytes([0xEF, 0x02, 0x01]))  # IAD triple
        self.assertEqual(d[7], 64)  # EP0 maxpacket (HS)
        self.assertEqual(d[8:10], bytes([0x09, 0x12]))  # VID 0x1209
        self.assertEqual(d[10:12], bytes([0x01, 0x00]))  # PID 0x0001

    def test_config_walk(self):
        d = self.cfg
        self.assertEqual(len(d), 75)
        self.assertEqual(d[0], 9)
        self.assertEqual(d[1], 2)  # CONFIGURATION
        total = d[2] | (d[3] << 8)
        self.assertEqual(total, 75)
        off, descs = 0, []
        while off < len(d):
            ln = d[off]
            self.assertGreater(ln, 1)
            descs.append((d[off + 1], off, ln))
            off += ln
        self.assertEqual(off, 75)
        types = [t for t, _, _ in descs]
        self.assertEqual(types, [2, 11, 4, 0x24, 0x24, 0x24, 0x24, 5, 4, 5, 5])

    def test_endpoints(self):
        d = self.cfg
        # offsets from research/c12-cdc-acm.md section 7.1
        self.assertEqual(d[45 + 2], 0x81)  # notify IN
        self.assertEqual(d[61 + 2], 0x82)  # bulk IN
        self.assertEqual(d[68 + 2], 0x02)  # bulk OUT
        # HS bulk maxpacket 512 = 00 02 LE
        self.assertEqual(d[61 + 4:61 + 6], bytes([0x00, 0x02]))
        self.assertEqual(d[68 + 4:68 + 6], bytes([0x00, 0x02]))

    def test_strings(self):
        for name, idx in [
            ("dwc3_str_lang", 0), ("dwc3_str_mfr", 1),
            ("dwc3_str_prod", 2), ("dwc3_str_ser", 3),
            ("dwc3_str_if0", 4), ("dwc3_str_if1", 5),
            ("dwc3_str_func", 6),
        ]:
            b = extract_array(self.text, name)
            self.assertEqual(b[0], len(b), name)
            self.assertEqual(b[1], 3, name)
            self.assertEqual(len(b) % 2, 0, name)


if __name__ == "__main__":
    unittest.main(verbosity=2)
