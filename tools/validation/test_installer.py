"""Offline installer transaction tests. No game, toolchain or user profile is used."""
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "installer"))
import transaction as tx


class UpdateTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        base = Path(folder.name)
        self.root = base / "existing installation"
        (self.root / ".reborn").mkdir(parents=True)
        self.exe = self.root / tx.EXE
        self.exe.write_bytes(b"old")
        (self.root / "user.ini").write_bytes(b"mine")
        self.allowed = {tx.EXE, tx.STATE, "textures/new"}
        self.files = {tx.EXE: base / "game", "textures/new": base / "image"}
        for path in self.files.values():
            path.write_bytes(b"new")

    def upgrade(self):
        tx.install(self.root, self.files, {"format": 1}, self.allowed)

    def verify_original(self):
        self.assertEqual(self.exe.read_bytes(), b"old")
        self.assertEqual((self.root / "user.ini").read_bytes(), b"mine")
        for name in (tx.STATE, tx.PENDING, "textures/new"):
            self.assertFalse((self.root / name).exists())

    def test_optional_ray_query_pair_rolls_back_together(self):
        for name in ("rq.dll", "rq.so"):
            with self.subTest(module=name):
                pair = {"rt/rq.json": self.root.parent / "manifest",
                        "rt/" + name: self.root.parent / name}
                for path in pair.values():
                    path.write_bytes(b"fixture")
                allowed = self.allowed | set(pair)
                tx.install(self.root, {**self.files, **pair}, {"format": 1}, allowed)
                for path in pair:
                    self.assertEqual((self.root / path).read_bytes(), b"fixture")
                tx.rollback(self.root, allowed)
                self.verify_original()
                for path in pair:
                    self.assertFalse((self.root / path).exists())

    def test_same_version_does_not_consume_rollback(self):
        self.upgrade()
        before = (self.root / tx.STATE).read_bytes()
        self.upgrade()
        self.assertEqual(before, (self.root / tx.STATE).read_bytes())
        tx.rollback(self.root, self.allowed)
        self.verify_original()

    @unittest.skipUnless(os.name == "posix", "ELF permissions")
    def test_executable_mode_restored(self):
        self.exe.chmod(0o750)
        self.files[tx.EXE].chmod(0o755)
        self.upgrade()
        self.assertEqual(self.exe.stat().st_mode & 0o777, 0o755)
        tx.rollback(self.root, self.allowed)
        self.assertEqual(self.exe.stat().st_mode & 0o777, 0o750)
        self.verify_original()

    @unittest.skipUnless(sys.platform == "linux", "Linux update lock")
    def test_concurrent_installer(self):
        with tx.lock(self.root):
            with self.assertRaises(BlockingIOError), tx.lock(self.root):
                self.fail("acquired lock twice")

    @unittest.skipUnless(sys.platform == "linux", "running ELF")
    def test_busy_game(self):
        import shutil
        import subprocess
        shutil.copy("/bin/sleep", self.exe)
        with subprocess.Popen([self.exe, "10"]) as proc:
            try:
                with self.assertRaisesRegex(ValueError, "Close Reborn"), tx.lock(self.root):
                    self.fail("allowed update of a running game")
            finally:
                proc.terminate()

    def test_multi_update(self):
        self.upgrade()
        self.files[tx.EXE].write_bytes(b"newer")
        self.upgrade()
        tx.rollback(self.root, self.allowed)
        self.assertEqual(self.exe.read_bytes(), b"new")
        tx.rollback(self.root, self.allowed)
        self.verify_original()

    def test_mod_conflict(self):
        self.upgrade()
        (self.root / "textures/new").write_bytes(b"mod")
        with self.assertRaises(ValueError):
            tx.rollback(self.root, self.allowed)
        self.assertEqual(self.exe.read_bytes(), b"new")
        self.assertFalse((self.root / tx.PENDING).exists())

    def test_locked_game(self):
        replace = os.replace

        def fail(src, dest):
            if dest == self.exe:
                raise PermissionError("locked")
            replace(src, dest)

        with patch.object(os, "replace", fail), self.assertRaises(PermissionError):
            self.upgrade()
        self.verify_original()

    def test_interruption_and_recovery(self):
        replace = os.replace

        def interrupt(src, dest):
            replace(src, dest)
            if dest == self.exe:
                raise KeyboardInterrupt

        with patch.object(os, "replace", interrupt), self.assertRaises(KeyboardInterrupt):
            self.upgrade()
        self.assertTrue((self.root / tx.PENDING).is_file())
        tx.recover(self.root, self.allowed)
        self.verify_original()

    def test_invalid_backup(self):
        self.upgrade()
        ident = tx.read_json(self.root / tx.STATE)["transaction"]
        (tx.history(self.root, ident) / "before" / tx.EXE).write_bytes(b"bad")
        with self.assertRaises(ValueError):
            tx.rollback(self.root, self.allowed)
        self.assertEqual(self.exe.read_bytes(), b"new")

    def test_disallowed_paths(self):
        for name in ("../user.ini", "x/y/../../a", "C:/bad", "/bad", "file:stream"):
            with self.assertRaises(ValueError):
                tx.safe_path(self.root, name)
        self.files["user.ini"] = self.files[tx.EXE]
        with self.assertRaises(ValueError):
            self.upgrade()
        self.verify_original()


if __name__ == "__main__":
    unittest.main()
