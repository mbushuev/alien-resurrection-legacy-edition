"""Synthetic CPU tests for temporal restoration. No checkpoints required."""
from pathlib import Path
import sys
import unittest

import numpy as np
import torch

sys.path.append(str(Path(__file__).resolve().parents[1]))
from fmv_intro_restore import consensus, chunks, merge, colour_planes, H, W, N


class RestoreTests(unittest.TestCase):
    def setUp(self):
        torch.set_num_threads(3)
        self.pairs = torch.zeros(4, 2, H//4, W//4, 2)
        self.source = torch.full((5, 1, H, W), 46.)

    def test_isolated_picture(self):
        self.pairs[1:3].fill_(-32768)
        self.source[2].add_(2.)
        candidate = torch.full_like(self.source, 16.)
        candidate[2].zero_()
        stable, detail = consensus(self.source, candidate, self.pairs)
        torch.testing.assert_close(stable, self.source[2:3])
        torch.testing.assert_close(detail, candidate[2:3])

    def test_transient_detail(self):
        candidate = torch.zeros_like(self.source)
        candidate[2].fill_(20.)
        _, detail = consensus(self.source, candidate, self.pairs)
        self.assertLess(float(detail[0, 0, 150, 150]), 6.)

    def test_reverse_motion_disagrees(self):
        self.pairs[:, 0, :, :, 0] = 192
        candidate = torch.zeros_like(self.source)
        candidate[2].fill_(20.)
        _, detail = consensus(self.source, candidate, self.pairs)
        torch.testing.assert_close(detail, candidate[2:3])

    def test_uniform_luminance(self):
        rgb = self.source.expand(-1, 3, -1, -1)
        result = merge(rgb, rgb[:, :, ::4, ::4], self.source+18, self.pairs, np.array([960]))
        torch.testing.assert_close(result, self.source[2:3])

    def test_chroma_gate(self):
        channels = np.full((5, H*W*3//2), 128, np.uint8)
        channels[2, H*W:] = 130
        stable = colour_planes(channels, self.pairs, self.source)
        torch.testing.assert_close(stable, torch.full_like(stable, 128.8))
        channels[2, H*W:] = 150
        changed = colour_planes(channels, self.pairs, self.source)
        torch.testing.assert_close(changed, torch.full_like(changed, 150.))
        channels[2, H*W:] = 130
        self.pairs.fill_(-32768)
        cut = colour_planes(channels, self.pairs, self.source)
        torch.testing.assert_close(cut, torch.full_like(cut, 130.))

    def test_batch_edges(self):
        seq = np.arange(N)
        for size in (4, 6, 8):
            groups = chunks(((i, seq[i:i+size]) for i in range(0, N, size)), size)
            centres = []
            for i, batch in groups:
                np.testing.assert_array_equal(batch, np.arange(i-2, i+size+2).clip(0, N-1))
                centres.extend(batch[2:-2])
            np.testing.assert_array_equal(centres, seq)


if __name__ == "__main__":
    unittest.main()
