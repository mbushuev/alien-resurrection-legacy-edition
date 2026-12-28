"""CPU invariants for the temporal intro pipeline. No game data required."""
from pathlib import Path
import sys
import unittest

import numpy as np
import torch

sys.path.append(str(Path(__file__).resolve().parents[1]))
from fmv_intro_trial import neighbours
from fmv_detail import peak, recover, resolve, stable_patches, up


class IntroDetailTest(unittest.TestCase):
    def test_isolate_cuts_and_single_frame_shot(self):
        frames = np.repeat(np.array([0, 0, 255, 0, 0, 0], np.uint8)[:, None, None, None],
                           3, axis=-1)
        np.testing.assert_array_equal(neighbours(frames),
                                      [[0, 0, 0, 1, 1], [0, 0, 1, 1, 1],
                                       [2, 2, 2, 2, 2], [3, 3, 3, 4, 5],
                                       [3, 3, 4, 5, 5], [3, 4, 5, 5, 5]])

    def test_flat_areas_reject_unsupported_detail(self):
        flat = torch.full((2, 3, 9, 15), .4)
        invented = torch.zeros_like(flat)
        invented[:, :, :, ::2] = .8
        torch.testing.assert_close(recover(flat, flat, invented), flat)
        torch.testing.assert_close(resolve(flat, up(invented), 1-up(invented)), up(flat))

    def test_super_resolution_bounded_per_channel(self):
        generator = torch.Generator().manual_seed(7)
        clean = torch.rand(3, 3, 10, 12, generator=generator)
        high = torch.randn(3, 3, 40, 48, generator=generator)
        for span in (None, -high):
            result = resolve(clean, high, span)
            self.assertTrue((result <= up(peak(clean))).all())
            self.assertTrue((result >= -up(peak(-clean))).all())

    def test_reuse_only_small_static_changes(self):
        current = torch.full((1, 3, 5, 7), .5)
        idle = torch.zeros_like(current)
        torch.testing.assert_close(stable_patches(current, idle, current+.01), current+.0052)
        torch.testing.assert_close(stable_patches(current, idle+.05, current+.01), current)
        torch.testing.assert_close(stable_patches(current, idle, current+.10), current)


if __name__ == "__main__":
    unittest.main()
