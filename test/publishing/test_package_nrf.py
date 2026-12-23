import importlib.util
from pathlib import Path
import struct
import tempfile
import unittest

spec = importlib.util.spec_from_file_location("package_nrf", Path(__file__).resolve().parents[2] / "tools/package_nrf.py")
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)


def block(address, family=module.FAMILY, flags=0x2000):
    data = bytearray(512)
    struct.pack_into("<8I", data, 0, 0x0A324655, 0x9E5D5157, flags, address, 256, 0, 1, family)
    data[32:32+7] = b"VERSION"
    struct.pack_into("<I", data, 508, 0x0AB16F30)
    return data


class NrfPackageTests(unittest.TestCase):
    def test_application_image(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            uf2 = root / "test.uf2"
            uf2.write_bytes(block(module.START))
            info = module.package(uf2, root/"release", "a"*40, "VERSION")
            self.assertEqual(info["start"], module.START)
            self.assertEqual(info["end"], module.START+256)
            self.assertTrue((root/"release"/info["file"]).is_file())

    def test_refuse_outside_app_and_wrong_family(self):
        with tempfile.TemporaryDirectory() as temp:
            uf2 = Path(temp)/"test.uf2"
            for data in (block(0), block(module.END), block(module.START, family=0),
                         block(module.START, flags=0)):
                uf2.write_bytes(data)
                with self.assertRaises(ValueError):
                    module.validate_uf2(uf2)
