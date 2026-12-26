# SPDX-License-Identifier: GPL-2.0-or-later
import unittest
from mac_battle import raw_720_receipt

class VideoOut720(unittest.TestCase):
    def lines(self):
        for frame in range(3840,4501,60):
            yield f"Mac raw outputs at {frame}: 60 new, 60 total, 1200000000 ns, 0 generated"
            yield f"Mac pixel check at {frame}: 59 different, 60 outputs, 49.167 FPS distinct, 0.050 ms readback per output"

    def test_12_exact_output_windows_without_generated_frames(self):
        r=raw_720_receipt(self.lines(),3101)
        self.assertTrue(r["complete"])
        self.assertEqual(r["raw_new_game_draws"],720)
        self.assertEqual(r["pixel_changes"],708)
        self.assertEqual(r["new_draws_per_second"],50)
        self.assertEqual(r["slowest_60_output_new_draws_per_second"],50)

    def test_missing_duplicate_or_generated_rejected(self):
        rows=list(self.lines())
        self.assertFalse(raw_720_receipt(rows[1:],3101)["complete"])
        self.assertFalse(raw_720_receipt([*rows,rows[0]],3101)["complete"])
        rows[0]=rows[0].replace("0 generated","1 generated")
        self.assertFalse(raw_720_receipt(rows,3101)["complete"])

    def test_per_frame_raw_intervals_must_agree_with_every_block(self):
        lines=list(self.lines())
        for frame in range(3781,4501):
            changed=0 if (frame-3781)%60==59 else 1
            lines.append(f"Mac exact output {frame}: 20000000 ns, drawn=1, changed={changed}, generated=0")
        receipt=raw_720_receipt(lines,3101)
        self.assertTrue(receipt["precise_intervals"]["complete"])
        self.assertEqual(receipt["precise_intervals"]["new_draw_p99_ms"],20)
        self.assertEqual(receipt["precise_intervals"]["worst_sliding_60_output_new_draws_per_second"],50)
        self.assertEqual(receipt["precise_intervals"]["new_draw_low1_count"],8)
        self.assertEqual(receipt["precise_intervals"]["new_draw_low1_fps"],50)
        # Slowest eight total 200 ms. Keep totals per block unchanged.
        lines[-1]=lines[-1].replace("20000000","60000000")
        for i in range(2,6):
            lines[-i]=lines[-i].replace("20000000","10000000")
        self.assertEqual(raw_720_receipt(lines,3101)["precise_intervals"]["new_draw_low1_fps"],40)
        lines[-1]=lines[-1].replace("60000000","60000001")
        self.assertFalse(raw_720_receipt(lines,3101)["precise_intervals"]["complete"])
