"""Run a private DuckStation recording on Windows using a fresh portable copy."""
import argparse
import ctypes as C
import ctypes.wintypes as W
from pathlib import Path
import subprocess
import time

# Only the game window created by this invocation receives messages.
user = C.windll.user32
callback = C.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)


def owner(hwnd):
    pid = W.DWORD()
    user.GetWindowThreadProcessId(W.HWND(hwnd), C.byref(pid))
    return pid.value


def window(pid):
    matches = []

    @callback
    def add(hwnd, _):
        if owner(hwnd) == pid:
            title = C.create_unicode_buffer(256)
            kind = C.create_unicode_buffer(256)
            user.GetWindowTextW(W.HWND(hwnd), title, 256)
            user.GetClassNameW(W.HWND(hwnd), kind, 256)
            rect = W.RECT()
            user.GetWindowRect(W.HWND(hwnd), C.byref(rect))
            if (title.value.startswith("Alien Resurrection") and "WindowIcon" in kind.value
                    and rect.right - rect.left >= 200 and rect.bottom - rect.top >= 150):
                matches.append(hwnd)
        return True

    user.EnumWindows(add, 0)
    if len(matches) != 1:
        raise RuntimeError("Expected one game window in the new process")
    return matches[0]


def capture(exe, cue, demo):
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = 0
    start = time.monotonic()
    proc = subprocess.Popen([exe, "-batch", "-nogui", "-nofullscreen", "-fastboot", "--", cue],
                            cwd=exe.parent, startupinfo=startup)

    def send(key, down):
        if proc.poll() is not None or owner(hwnd) != proc.pid:
            raise RuntimeError("Lost game window")
        vk = 0x76 if key == "F7" else ord(key)
        flags = 1 | (user.MapVirtualKeyW(vk, 0) << 16) | (0 if down else 0xc0000000)
        if not user.PostMessageW(W.HWND(hwnd), 0x100 if down else 0x101, vk, flags):
            raise RuntimeError("Key event failed")
        print(round(time.monotonic()-start, 4), key, down, flush=True)

    def tap(key, duration=.09):
        send(key, True)
        try:
            time.sleep(duration)
        finally:
            send(key, False)

    try:
        time.sleep(3)
        # A cold Vulkan pipeline cache can delay window creation.
        while True:
            try:
                hwnd = window(proc.pid)
                break
            except RuntimeError:
                if proc.poll() is not None or time.monotonic() - start > 20:
                    raise
                time.sleep(.1)
        tap("F7")
        with (exe.parent / "duckstation.log").open(encoding="utf-8", errors="replace") as log:
            while time.monotonic() - start < 260 and proc.poll() is None:
                line = log.readline()
                if "D/CDROM: Play " in line:
                    break
                if not line:
                    time.sleep(.01)
            else:
                raise RuntimeError("No menu Play")
        anchor = time.monotonic()
        print("Play", line.strip(), anchor-start, flush=True)
        route = [(75, "F7", .09)] if demo else [(4, "X", .135), (34.5, "R", .4), (36.5, "I", 2),
                                       (39.5, "W", 2), (45, "F7", .09)]
        for seconds, key, duration in route:
            time.sleep(max(0, anchor+seconds-time.monotonic()))
            tap(key, duration)
        time.sleep(1)
    finally:
        if proc.poll() is None:
            if "hwnd" in locals() and owner(hwnd) == proc.pid:
                user.PostMessageW(W.HWND(hwnd), 0x10, 0, 0)
            try:
                proc.wait(4)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
    if proc.returncode or not any((exe.parent / "videos").glob("*.mp4")):
        raise RuntimeError("Capture failed. Inspect the portable copy's log.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("portable", type=Path, help="unused disposable DuckStation runtime with BIOS")
    parser.add_argument("cue", type=Path)
    parser.add_argument("--gpu", action="store_true", help="Vulkan 4x with PGXP CPU mode")
    parser.add_argument("--demo", action="store_true", help="record first attract demo without player input")
    parser.add_argument("--wide", action="store_true", help="16:9 GPU projection in a private profile")
    args = parser.parse_args()
    root = args.portable.resolve(strict=True)
    cue = args.cue.resolve(strict=True)
    exe, = root.glob("duckstation-qt-x64*.exe")
    if (exe.resolve(strict=True).parent != root or not (root / "portable.txt").is_file() or
            not (root / "bios/scph5501.bin").is_file() or
            any((root / p).exists() for p in ("settings.ini", "memcards", "savestates", "videos",
                                              "duckstation.log", "gamesettings", "playtime.dat"))):
        parser.error("Use a fresh portable runtime with no user profile, data or settings")
    config = Path(__file__).with_name("duck_capture.ini").read_bytes()
    if args.gpu:
        config = (config.replace(b"Renderer = Software", b"Renderer = Vulkan")
                  .replace(b"ResolutionScale = 1", b"ResolutionScale = 4")
                  .replace(b"PGXPEnable = false", b"PGXPEnable = true\nPGXPCPU = true\n"
                           b"PGXPCulling = true\nPGXPTextureCorrection = true")
                  .replace(b"VideoWidth = 640", b"VideoWidth = 1280")
                  .replace(b"VideoHeight = 480", b"VideoHeight = 960")
                  .replace(b"VideoBitrate = 6000", b"VideoBitrate = 16000"))
    if args.wide:
        if not args.gpu:
            parser.error("--wide requires --gpu")
        config = (config.replace(b"[GPU]", b"[Display]\nAspectRatio = 16:9\n[GPU]\nWidescreenHack = true")
                  .replace(b"VideoWidth = 1280", b"VideoWidth = 1712"))
    with (root / "settings.ini").open("xb") as out:
        out.write(config)
    capture(exe, cue, args.demo)


if __name__ == "__main__":
    main()
