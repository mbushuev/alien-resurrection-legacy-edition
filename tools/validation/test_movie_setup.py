"""Offline local FMV installer checks without disc data or an encoder."""
import hashlib
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

TOOLS = Path(__file__).resolve().parents[1]
sys.path.extend([str(TOOLS / "installer"), str(TOOLS)])
import movie_setup as movies
import transaction as tx


class MovieSetupTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.tmp = Path(temp.name).resolve()
        self.target = self.tmp / "game"
        (self.target / "movies").mkdir(parents=True)
        self.track = self.tmp / "test.bin"
        self.track.write_bytes(b"x" * 2352)
        self.files = {}
        self.opts = SimpleNamespace(smooth_movies=True)
        extents = {2: (0, 1, tx.sha(self.track))}
        for mock in (patch.object(movies, "EXTENTS", extents),
                     patch.object(movies, "NAMES", {2: "movies/2.mkv"}),
                     patch.object(movies, "decoder", return_value="ffmpeg")):
            mock.start()
            self.addCleanup(mock.stop)

    def stage(self, old=None):
        return movies.stage(self.opts, self.track, self.tmp, self.target,
                            self.files, old or {}, lambda *args: None)

    def test_disabled_preserves_receipt(self):
        self.opts.smooth_movies = False
        old = {"movies": {"recipe": "previous"}}
        self.assertEqual(self.stage(old), old)
        self.assertEqual(self.files, {})

    def test_keep_user_media(self):
        for ext in ["mp4", "mkv"]:
            f = self.target / f"movies/2.{ext}"
            f.write_bytes(b"user")
            self.assertEqual(self.stage(), {})
            self.assertEqual(f.read_bytes(), b"user")
            f.unlink()
        self.assertEqual(self.files, {})

    def test_bad_sector_stops_before_decode(self):
        self.track.write_bytes(b"truncated")
        with patch.object(movies, "build") as build, self.assertRaises(ValueError):
            self.stage()
        build.assert_not_called()
        self.assertFalse(self.files)

    def test_upgrade_reuse_rollback(self):
        def encode(tool, source, tmp, mid, smooth):
            self.assertTrue(smooth)
            output = tmp / movies.NAMES[mid]
            output.write_bytes(b"smooth")
            return {"file_sha256": tx.sha(output)}

        clip = self.target / "movies/2.mkv"
        clip.write_bytes(b"preview")
        preview = hashlib.sha256(tx.sha(clip).encode()).hexdigest()
        with patch.object(movies, "build", encode), patch.object(movies, "PREVIEWS", {preview}):
            state = self.stage()
        exe = self.tmp / "host"
        exe.write_bytes(b"new")
        (self.target / tx.EXE).write_bytes(b"old")
        self.files[tx.EXE] = exe
        allowed = movies.MANAGED | {tx.STATE, tx.EXE}
        with tx.lock(self.target):
            tx.install(self.target, self.files, dict(state), allowed)
            self.assertEqual(clip.read_bytes(), b"smooth")
            self.files.clear()
            self.assertEqual(self.stage(state), state)
            self.assertFalse(self.files)
            tx.rollback(self.target, allowed)
            self.assertEqual(clip.read_bytes(), b"preview")


if __name__ == "__main__":
    unittest.main()
