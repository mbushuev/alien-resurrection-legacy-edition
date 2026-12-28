"""Source and regression guards for native-rate intro F."""
from pathlib import Path
import sys
import unittest

sys.path.append(str(Path(__file__).resolve().parents[1]))

import cv2
import numpy as np
from fmv_intro_calibrate import h, w, response, track


class CalibrationTests(unittest.TestCase):
    def setUp(self):
        cv2.setNumThreads(1)
        self.flat = np.full((h, w), 80., np.float32)
        self.ridge = self.flat.copy()
        self.ridge[:, ::4] += 12.

    def test_no_external_content(self):
        # Even a strong line present only in the reference cannot produce a gain.
        x = response(self.flat, self.flat, self.ridge)
        self.assertEqual(x.shape, (40, 80))
        self.assertTrue(np.all(x == 0))

    def test_contrast_correlation(self):
        direct = response(self.ridge, self.flat, self.ridge)
        reverse = response(self.ridge, self.flat, 2*self.flat-self.ridge)
        self.assertGreater(float(direct.mean()), .65)
        self.assertTrue(np.all(reverse == 0))
        self.assertLessEqual(float(direct.max()), 1.35)

    def test_no_borrowing_across_cuts(self):
        pos = np.indices((h, w), np.float32)[::-1].transpose(1, 2, 0).copy()
        fields = np.zeros((8, 2, h, w, 2), np.int16)
        fields[5].fill(-32768)
        fields[1].fill(-32768)
        self.assertEqual([j for j, *_ in track(fields, 4, 1, pos, True)], [5])
        self.assertEqual([j for j, *_ in track(fields, 4, -1, pos, True)], [3, 2])

    def test_reverse_flow_gate(self):
        pos = np.indices((h, w), np.float32)[::-1].transpose(1, 2, 0).copy()
        fields = np.zeros((4, 2, h, w, 2), np.int16)
        fields[1, 0, :, :, 0] = 128
        _, _, trust, _ = next(track(fields, 1, 1, pos, False))
        self.assertFalse(trust.any())
        fields[1, 1, :, :, 0] = -128
        _, _, trust, _ = next(track(fields, 1, 1, pos, False))
        self.assertEqual(float(trust[10, 10]), 1.)
        self.assertEqual(float(trust[10, -1]), 0.)


if __name__ == "__main__":
    unittest.main()
