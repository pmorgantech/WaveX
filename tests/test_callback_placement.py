"""Controls for the linked callback placement gate (no ARM tools needed)."""

import importlib.util
import unittest
from pathlib import Path

root = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location(
    "callback_placement",
    root / "scripts/check_callback_placement.py",
)
placement = importlib.util.module_from_spec(spec)
spec.loader.exec_module(placement)
LINKER = """.wavex_callback_text : {
*(.text._ZN*12VoiceManager12TriggerBatchI*LiveNoteRuntime*)
*(.text._ZN*Helper*)
} > RAM_D2"""
SYMBOLS = """30008000 T __wavex_callback_start__
3000a000 T __wavex_callback_end__
30008000 00000400 W _ZN12VoiceManager12TriggerBatchI_ordinary_LiveNoteRuntime
30008000 00000400 W _ZN12VoiceManager12TriggerBatchI_alias_LiveNoteRuntime
30008400 00000400 W _ZN12VoiceManager12TriggerBatchI_fallback_LiveNoteRuntime
30008800 00000020 W _ZNHelper
"""


class CallbackPlacementTest(unittest.TestCase):
    def test_unique_bodies_ignore_aliases(self):
        self.assertEqual(placement.check(SYMBOLS, LINKER), 3)

    def test_veneer_may_remain_with_itcm_caller(self):
        veneer = "0000e000 00000008 t ___ZNHelper_veneer\n"
        self.assertEqual(placement.check(SYMBOLS + veneer, LINKER), 3)

    def test_rejects_qspi_body(self):
        with self.assertRaisesRegex(ValueError, "outside SRAM"):
            placement.check(SYMBOLS.replace("30008800", "90040000"), LINKER)

    def test_requires_both_live_bodies(self):
        without_fallback = "\n".join(
            x for x in SYMBOLS.splitlines() if "fallback" not in x
        )
        with self.assertRaisesRegex(ValueError, "both live-admission"):
            placement.check(without_fallback, LINKER)

    def test_rejects_end_boundary_and_bad_alignment(self):
        with self.assertRaisesRegex(ValueError, "outside SRAM"):
            placement.check(SYMBOLS.replace("30008800", "3000a000"), LINKER)
        with self.assertRaisesRegex(ValueError, "alignment"):
            unaligned = SYMBOLS.replace("3000a000 T", "3000a001 T")
            placement.check(unaligned, LINKER)

    def test_rejects_dma_region_and_empty_selectors(self):
        with self.assertRaisesRegex(ValueError, "CPU D2"):
            dma_region = SYMBOLS.replace("30008000 T", "30000000 T")
            placement.check(dma_region, LINKER)
        with self.assertRaisesRegex(ValueError, "no callback"):
            placement.check(SYMBOLS, ".wavex_callback_text : {} > RAM_D2")


if __name__ == "__main__":
    unittest.main()
