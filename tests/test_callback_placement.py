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

    def test_raw_bench_requires_dtcm_counters_and_excludes_control(self):
        symbols = "\n".join(
            row for row in SYMBOLS.splitlines() if "LiveNoteRuntime" not in row
        )
        symbols += """
20000000 00004400 B wavex_raw_dsp_report
20004400 00000004 B wavex_raw_dsp_dma_errors
20004404 00000004 B wavex_raw_dsp_sai_errors
00001000 00000080 T __wrap_HAL_DMA_IRQHandler
90002000 00000002 T Default_Handler
90002000 00000002 W UART4_IRQHandler
"""
        self.assertEqual(placement.check(symbols, LINKER, True), 1)
        for forbidden in ("_ZNSequencerTransport", "_ZNLinkSend", "f_mount"):
            with self.subTest(forbidden=forbidden):
                with self.assertRaisesRegex(ValueError, "excluded subsystem"):
                    extra = f"90000000 00000080 T {forbidden}\n"
                    placement.check(symbols + extra, LINKER, True)
        seq = symbols + "90000000 00000080 T _ZNSequencerTransport\n"
        self.assertEqual(placement.check(seq, LINKER, True, 1), 1)
        with self.assertRaisesRegex(ValueError, "excluded subsystem"):
            placement.check(seq, LINKER, True, 4)
        sd = symbols + "90000000 00000080 T f_mount\n"
        self.assertEqual(placement.check(sd, LINKER, True, 32), 1)
        with self.assertRaisesRegex(ValueError, "excluded subsystem"):
            placement.check(sd, LINKER, True, 1)
        for rx in ("UartLinkProcess", "process_rx_frames", "StartReceive"):
            extra = f"90000000 00000080 T _ZN{rx}\n"
            with self.subTest(rx=rx):
                for tx_only in (8, 24):
                    with self.assertRaisesRegex(
                        ValueError, "excluded subsystem"
                    ):  # noqa: E501
                        placement.check(symbols + extra, LINKER, True, tx_only)
                self.assertEqual(
                    placement.check(symbols + extra, LINKER, True, 12), 1
                )  # noqa: E501
        with self.assertRaisesRegex(ValueError, "outside static DTCM"):
            bad = symbols.replace("20000000 00004400", "24000000 00004400")
            placement.check(bad, LINKER, True)


if __name__ == "__main__":
    unittest.main()
