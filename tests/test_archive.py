"""Run with python -B -m unittest discover -s tests -p test_archive.py.

Tiny synthetic tables only. No Steam installation, recipe or game files needed.
"""
from pathlib import Path
import struct
import sys
from tempfile import TemporaryDirectory
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import verify_archive as va
sys.path.pop(0)


def synthetic_block() -> bytes:
    # One action, one event, one condition. Leave a marker in the spare header.
    head = bytearray(80)
    struct.pack_into("<I6H", head, 0, 64, 1, 176, 1, 128, 1, 1)
    head[47] = 99
    struct.pack_into("<H", head, 48, 16)
    struct.pack_into("<4H", head, 64, 1, 0, 1, 0)
    body = bytearray(60)
    struct.pack_into("<I", body, 0, 7)
    parts = (head, bytes(176), bytes(128), bytes(64), b"four", b"", b"six")
    for i, part in enumerate(parts):
        struct.pack_into("<II", body, 4 + 8 * i, len(body), len(part))
        body.extend(part)
    return bytes(body)


def synthetic_files() -> dict[str, bytes]:
    block = synthetic_block()
    archive = bytearray(18432)
    load = bytearray(struct.pack("<I", 520))
    for i in range(520):
        payload = block if i < 518 else b"opaque"
        size = len(payload)
        struct.pack_into("<4Q", archive, 32 * (i + 1), len(archive), size, size, 0)
        load.extend(struct.pack("<3I", i, size, 0x2E2E0000))
        archive.extend(payload.ljust(2048, b"\x00"))
    struct.pack_into("<4sIQQQ", archive, 0, b"K300", 0, 520, len(archive), 2048)
    return {va.ARCHIVE: bytes(archive), va.LOAD: bytes(load), va.ORDER: b"order"}


PLAN = b"""N2SE 1
B 0 16
D 1 0 0 1 22
D 1 1 0 2 41
D 2 1 0
D 3 1 0 0 7
D 3 2 1 1 9
R 0 0 -1 1 2
R 1 1 1
E
"""


class ArchiveTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.source = synthetic_files()

    def test_record_origins_and_rows(self):
        output = va.rebuild(self.source, PLAN)
        self.assertEqual(self.source, synthetic_files())
        self.assertEqual(output[va.ORDER], self.source[va.ORDER])
        self.assertEqual(va.audit(output), va.Stats(518, 519, 519, 520))
        before = dict(va.directory(self.source[va.ARCHIVE], self.source[va.LOAD]))
        after = dict(va.directory(output[va.ARCHIVE], output[va.LOAD]))
        self.assertEqual([i for i in before if before[i] != after[i]], [0])
        parts, rows = va.parse_block(after[0], va.Stats())
        self.assertEqual(rows, [((0,), (0, 2)), ((1,), (1,))])
        self.assertEqual(parts[0][47], 99)
        self.assertEqual(struct.unpack_from("<2H", parts[0], 48), (16, 32))
        self.assertEqual(parts[1][1], 22)
        self.assertEqual(parts[1][177:179], bytes((0, 41)))
        self.assertEqual(parts[3][128:130], bytes((7, 9)))
        self.assertEqual(parts[4:], [b"four", b"", b"six"])

    def test_recipe_grammar(self):
        for bad in (b"", b"N2SE 2\nB 0 0\nE", b"N2SE 1\nB 0 0", b"N2SE 1\nE",
                    b"N2SE 1\nB 1 0\nE\nB 1 0\nE", b"N2SE 1\nB 518 0\nE",
                    b"N2SE 1\nB 0 3\nE", b"N2SE 1\nB 1 0\nB 2 0\nE",
                    b"N2SE 1\nB 0 0\nD 4 0 0\nE", b"N2SE 1\nB 0 0\nR -1 0\nE",
                    b"N2SE 1\nB 1 0\nR 0 65536\nE", b"N2SE 1\nB 1 0\nX 1 2\nE"):
            with self.subTest(recipe=bad), self.assertRaises(ValueError):
                va.parse_recipe(bad)

    def test_recipe_bounds(self):
        for command in (b"D 1 2 0", b"D 2 0 1", b"D 3 0 0 64 0", b"D 3 0 0 0 256",
                        b"D 1 0 0 2 3 2 4", b"D 1 0 0\nD 1 0 0", b"R 0 0\nR 0 0",
                        b"R 0 0 -1", b"R 0 0 -1 0", b"R 0 0 -1 2", b"R 0 0 1",
                        b"R 0 1", b"R 1 0", b"D 1 1 0", b"D 2 1 0",
                        b"D 1 1 0\nR 1 0 -1 1", b"D 1 1 0\nR 1 1"):
            with self.subTest(command=command), self.assertRaises(ValueError):
                va.rebuild(self.source, b"N2SE 1\nB 0 0\n" + command + b"\nE\n")
        with self.assertRaises(ValueError):
            va.rebuild(self.source, b"N2SE 1\nB 0 65520\nE\n")

    def test_bad_directories_and_last_action_block(self):
        last = 18432 + 517 * 2048
        for name, offset in ((va.ARCHIVE, 0), (va.ARCHIVE, 16), (va.ARCHIVE, 32 * 520),
                             (va.ARCHIVE, 32 * 520 + 16), (va.ARCHIVE, -1),
                             (va.LOAD, 0), (va.LOAD, 8 + 12 * 519), (va.ARCHIVE, last + 4),
                             (va.ARCHIVE, last + 60 + 14), (va.ARCHIVE, last + 60 + 48),
                             (va.ARCHIVE, last + 60 + 66), (va.ARCHIVE, last + 60 + 70)):
            damaged = bytearray(self.source[name])
            damaged[offset] ^= 1
            with self.subTest(file=name, offset=offset), self.assertRaises(ValueError):
                va.rebuild({**self.source, name: bytes(damaged)}, PLAN)

    def test_pins_and_output_safety(self):
        with self.assertRaises(ValueError):
            va.verified(bytes(va.RECIPE[0]), va.RECIPE, "recipe")
        with TemporaryDirectory() as tmp:
            folder = Path(tmp)
            game = folder / "Nioh2"
            original = game / "archive"
            original.mkdir(parents=True)
            for dest in (folder, original / "child", game / "mods", va.ROOT / "test-output"):
                with self.subTest(dest=dest), self.assertRaises(ValueError):
                    va.write_new(dest, {}, original)
            # A wrong length after exclusive creation must leave no partial set.
            with self.assertRaises(ValueError):
                va.write_new(folder / "new", self.source, original)
            self.assertFalse((folder / "new").exists())


if __name__ == "__main__":
    unittest.main()
