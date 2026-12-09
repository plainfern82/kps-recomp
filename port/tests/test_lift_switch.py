"""The converter must treat an MPW switch table as data (the bug that froze Digital Puppets).

Needs the patched macrecomp checkout (setup.py makes it, CI clones it): set KPS_MACRECOMP to its
folder or leave it at tools/macrecomp beside this repository. No disc and no game bytes: the code
below is written by hand.
"""
import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
MR = os.environ.get("KPS_MACRECOMP", os.path.join(HERE, "..", "..", "tools", "macrecomp"))
sys.path.insert(0, os.path.join(MR, "tools"))
try:
    import lift68k  # noqa: E402
except ImportError as why:      # capstone missing, or the converter not checked out yet
    lift68k = None
    WHY = f"cannot import the converter ({why}); run setup.py, or pip install capstone==5.0.9"


def setUpModule():
    if lift68k is None:
        raise unittest.SkipTest(WHY)


def words(*w):
    return b"".join(x.to_bytes(2, "big") for x in w)


# 00 link a6,#0     04 move.w d0,d1    06 add.w d1,d1
# 08 move.w $10(pc,d1.w),d1            0c jmp $0e(pc,d1.w)
# 10 table: four word offsets from 0e, so cases at 18, 1a, 1c, 1e
# 18 moveq #0,d0   1a moveq #1,d0   1c moveq #2,d0   1e rts
CODE = words(0x4E56, 0x0000, 0x3200, 0xD241, 0x323B, 0x1006, 0x4EFB, 0x1000,
             0x000A, 0x000C, 0x000E, 0x0010,
             0x7000, 0x7001, 0x7002, 0x4E75)


class SwitchTable(unittest.TestCase):
    def test_table_is_found(self):
        self.assertEqual(lift68k.switch_tables(CODE), {0x10: (0x18, [0x18, 0x1A, 0x1C, 0x1E])})

    def test_plain_code_has_no_table(self):
        self.assertEqual(lift68k.switch_tables(words(0x4E56, 0x0000, 0x7000, 0x4E5E, 0x4E75)), {})

    def test_first_case_is_an_instruction(self):
        lift68k.SWITCH_TABLES.clear()
        lift68k.SWITCH_TABLES.update(lift68k.switch_tables(CODE))
        try:
            stream = lift68k.decode_stream(CODE, 0, len(CODE), set())
        finally:
            lift68k.SWITCH_TABLES.clear()
        at = {it[1].address: it[1].mnemonic for it in stream if it[0] == "ins"}
        self.assertEqual(at.get(0x18), "moveq", "the table swallowed the first case")
        self.assertTrue(all(not 0x10 <= a < 0x18 for a in at), "table bytes decoded as code")
        self.assertEqual([it[2] for it in stream if it[0] == "table"], [[0x18, 0x1A, 0x1C, 0x1E]])


if __name__ == "__main__":
    unittest.main()
