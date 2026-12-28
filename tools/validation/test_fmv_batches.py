"""Exercise neural_fmv chunking on CPU, without models or game files."""
from pathlib import Path
import sys
import unittest

import numpy as np
import torch

sys.path.append(str(Path(__file__).resolve().parents[1]))
from neural_fmv import anchor_batches, transition


class FakeNet:
    def __init__(self, video):
        self.video = video
        self.spans = []

    def enhance(self, batch):
        return torch.from_numpy(batch)

    def restore_shot(self, batch):
        symbols = batch[:, 0, 0, 0]
        self.spans.append(symbols.tolist())
        if np.ptp(symbols) > 40:
            raise AssertionError("scene boundary in VSR context")
        return self.enhance(batch)


class BatchTests(unittest.TestCase):
    def setUp(self):
        symbols = np.r_[np.arange(40), 200, np.arange(25), np.repeat(190, 28)]
        self.raw = np.broadcast_to(symbols[:, None, None, None], (len(symbols), 4, 4, 3)).copy().astype(np.uint8)

    def test_exact_anchor_order(self):
        for video in (False, True):
            for batch in (1, 2, 4, 8):
                for first, last in ((0, 0), (0, 93), (3, 92), (13, 39), (40, 40), (93, 93)):
                    with self.subTest(video=video, batch=batch, first=first, last=last):
                        net = FakeNet(video)
                        pos = first
                        for i, stop, imgs in anchor_batches(net, self.raw, first, last, batch):
                            self.assertEqual(i, pos)
                            np.testing.assert_array_equal(imgs.numpy(), self.raw[i:stop+1])
                            pos = stop
                        self.assertEqual(pos, last+1)
                        self.assertEqual(bool(net.spans), video)

    def test_context_and_transitions(self):
        net = FakeNet(True)
        list(anchor_batches(net, self.raw, 0, 38, 4))
        self.assertEqual(net.spans, [list(range(40)), list(range(24, 40))])
        for i, outcome in ((38, "motion"), (39, "cut"), (40, "cut"), (70, "hold")):
            self.assertEqual(transition(self.raw[i], self.raw[i+1]), outcome)


if __name__ == "__main__":
    unittest.main()
