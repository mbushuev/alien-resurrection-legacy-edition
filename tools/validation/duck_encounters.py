"""Sample SLUS-00633 on a fresh Windows DuckStation portable copy.

All game inputs go to the hidden test window. The game's RAM is exported
by DuckStation. Write the two New Game section fields, then read the live
clock and actor pool. Only lift fixtures reposition the player. Weapon
routes supply a magazine and reserve once before firing.
"""
import argparse
import ctypes as C
import mmap
from pathlib import Path
import struct
import subprocess
import time

from capture_duck import window, owner, user, W
from check_motion import require
from check_occlusion import place, POSES
from weapon_routes import GUN_ROUTES, LOADOUT, pulses, supply


def run(root, cue, out, routes):
    exe, = root.glob("duckstation-qt-x64*.exe")
    require(exe.resolve().parent == root and (root/"portable.txt").is_file() and
            (root/"bios/scph5501.bin").is_file() and not any((root/p).exists() for p in
            ("settings.ini", "memcards", "savestates", "duckstation.log", "gamesettings",
             "screenshots", "playtime.dat")), "Use a fresh disposable portable directory")
    cfg = Path(__file__).with_name("duck_capture.ini").read_text()
    cfg = (cfg.replace("[Main]", "[Hacks]\nExportSharedMemory = true\n[Main]")
           .replace("Renderer = Software", "Renderer = Vulkan\nPGXPCPU = true\n"
                    "PGXPCulling = true\nPGXPTextureCorrection = true")
           .replace("PGXPEnable = false", "PGXPEnable = true")
           .replace("ResolutionScale = 1", "ResolutionScale = 4")
           .replace("[Pad1]", "[Pad1]\nL1 = Keyboard/U\nR2 = Keyboard/T")
           .replace("[Hotkeys]", "[Hotkeys]\nSaveGameState1 = Keyboard/Q\nLoadGameState1 = Keyboard/E"))
    require("R1 = Keyboard/R" in cfg, "Unexpected trigger key")
    out.mkdir()
    with (root/"settings.ini").open("x") as f:
        f.write(cfg)
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = 0
    held = set()
    hwnd = ram = None
    proc = subprocess.Popen([exe, "-batch", "-nogui", "-nofullscreen", "-fastboot", "--", cue],
                            cwd=root, startupinfo=startup)

    def key(k, down):
        vk = 114 if k == "ff" else 121 if k == "shot" else ord(k)
        require(proc.poll() is None and owner(hwnd) == proc.pid, "Lost test window")
        flags = 1 | (user.MapVirtualKeyW(vk, 0) << 16) | (0 if down else 0xc0000000)
        require(user.PostMessageW(W.HWND(hwnd), 0x100 if down else 0x101, vk, flags), "Key failed")
        (held.add if down else held.discard)(k)

    def tap(k):
        key(k, True)
        time.sleep(.045)
        key(k, False)

    def u32(a):
        return struct.unpack_from("<I", ram, a)[0]

    def u16(a):
        return struct.unpack_from("<H", ram, a)[0]

    def elapsed():
        return u32(0xa49c4)

    def wait(fn, timeout):
        end = time.monotonic() + timeout
        while time.monotonic() < end and proc.poll() is None:
            if fn():
                return
            time.sleep(.002)
        raise RuntimeError(("Timed out", u16(0xa4612), elapsed()))

    def sample(f, tick, ob):
        print("[I rng  ]", tick, u32(0xa489c), file=f)
        print("[I game ]", tick, 32, 0, u32(0xa86a4), u32(0xa49c0), tick, ram[0xa4612], ram[0xa4613],
              ob, u16(ob+328), u16(ob+346), *struct.unpack_from("<iii", ram, ob+48),
              u16(ob+326), ram[0xa4a08], ram[0xa88e4], u16(ob+62), file=f)
        for i in range(96):
            o = 0x10d1d0 + 388*i
            kind = u16(o+322)
            if not ram[o+384] or not 9 <= kind <= 39:
                continue
            a = u32(o+96) & 0x1fffff
            if 0x10000 <= a <= 0x1ffbd8:
                print("[I actor]", tick, i, kind, u16(o+328), *struct.unpack_from("<iii", ram, o+48),
                      *struct.unpack_from("<iiiiii", ram, o+68), u16(o+346), u32(a+984),
                      *[u16(a+x) for x in (1018, 1020, 1022, 1028, 1060)], u16(o+62), file=f)
            state = u32(o+100) & 0x1fffff
            if not 0x10000 <= state <= 0x1fff80:
                continue
            if kind == 18:
                print("[I egg  ]", tick, i, ram[o+369], u16(o+342), u16(state+20),
                      u16(state+22), u16(state+16), u32(0xa489c), file=f)
            if i in (6, 7, 28, 29):
                print("[I mind ]", tick, i, kind, ram[state+2], ram[state+3], u32(state+44),
                      u32(state+72), u16(state+14), u32(0xa489c), u16(state+6),
                      u16(state+8), u16(state+16), u32(state+28), file=f)
            if kind == 19 and i in (12, 13):
                print("[I face ]", tick, ram[state+1], ram[state+3],
                      *[u16(state+j) for j in (8, 10, 12, 14, 16, 18)],
                      u32(state+24), u32(state+32), i, u32(0xa489c), ram[state+2], file=f)

    def play(label):
        lift = label in ("lift", "walls")
        weapon = label in GUN_ROUTES
        if weapon:
            slot = int(label[-1])
            dest, at = LOADOUT[slot]
        else:
            lv, sec = (3, 2) if lift else tuple(map(int, label))
            dest = sec*256 + lv
        require(u16(0xa4612) == 30, "No menu")
        key("X", True)
        wait(lambda: ram[0xa4612] == 1, 3)
        for address in (0xa4612, 0x96bbe):
            struct.pack_into("<H", ram, address, dest)
        time.sleep(.032)
        key("X", False)
        wait(lambda: u16(0xa4612) == dest and (u32(0xa49e8) & 0x1fffff) == 0x10d4d8
             and 0 < elapsed() < 100, 30)
        points = []
        supplied = False
        if weapon:
            schedule = [(at+50, "U", 6)] if slot not in (0, 5) else []
            schedule += [(at+370+t, "R", length) for t, length in pulses(label == "tap6")]
            shots = []
            limit = at+1150
        elif lift:
            points = list(range(7 if label == "lift" else len(POSES)))
            shots = [569+i*70 for i in points]
            schedule = [(339, "X", 6)]
            if label == "lift":
                schedule += [(1019, "T", 8), (1159, "T", 6)]
            limit = 1810 if label == "lift" else 1410
        else:
            anchor = {"84": 765, "79": 707, "78": 704, "74": 696}[label]
            schedule = [(anchor-380, "X", 6), (anchor, "I", 1000),
                        (anchor+590, "T", 6), (anchor+930, "T", 6)]
            shots = []
            limit = 3040 if label in ("74", "84") else anchor+1160
        events = sorted((t+dt, k, down) for t, k, length in schedule
                        for dt, down in [(0, True), (length, False)])
        last = None
        deadline = time.monotonic()+90
        with (out/(label+".log")).open("x") as f:
            while time.monotonic() < deadline and proc.poll() is None:
                tick = elapsed()
                ob = u32(0xa49e8) & 0x1fffff
                require(0x10000 <= ob <= 0x1ffe00 and u16(0xa4612) == dest, "Lost player or section")
                # The L06S07 grenade route can kill the shooter before
                # tick 1100 and stop the level clock.
                if tick >= limit or (tick > (at+370 if weapon else 1100) and not u16(ob+328)):
                    break
                if tick == last:
                    time.sleep(.0006)
                    continue
                last = tick
                if weapon and not supplied and tick >= at:
                    require((u32(0xa49f0) & 0x1fffff) == 0x11bcb8, "Unexpected inventory")
                    supply(ram, slot)
                    supplied = True
                if points and tick >= 529+70*points[0]:
                    for a, v, w in place(points.pop(0)):
                        struct.pack_into("<I" if w == 4 else "<H", ram, a, v)
                while events and tick >= events[0][0]:
                    _, k, down = events.pop(0)
                    key(k, down)
                    print(label, tick, k, down, flush=True)
                if shots and tick >= shots[0]:
                    shots.pop(0)
                    key("shot", True)
                    key("shot", False)
                if weapon:
                    weapon_id = ram[ob+368]
                    base = 0x11bcc4 + 2*slot
                    state = u32(0xa49ec) & 0x1fffff
                    print("[I arms ]", tick, weapon_id, u16(base), u16(base+16),
                          ram[state+54], ram[state+55], u32(0xbdc18), u32(0xa86a4), file=f)
                else:
                    sample(f, tick, ob)
                time.sleep(.0006)
            else:
                raise RuntimeError("Lost window or clock stalled")
        for k in list(held):
            key(k, False)
        time.sleep(.5)

    try:
        deadline = time.monotonic() + 30
        while hwnd is None:
            time.sleep(.25)
            try:
                hwnd = window(proc.pid)
            except RuntimeError:
                if proc.poll() is not None or time.monotonic() > deadline:
                    raise
        time.sleep(1)
        kernel = C.WinDLL("kernel32")
        kernel.OpenFileMappingW.restype = C.c_void_p
        name = "duckstation_" + str(proc.pid)
        handle = kernel.OpenFileMappingW(4, 0, name)
        require(handle, "No DuckStation RAM export")
        try:
            ram = mmap.mmap(-1, 2097152, tagname=name)
        finally:
            kernel.CloseHandle(C.c_void_p(handle))
        tap("ff")
        menu = lambda: u16(0xa4612) == 30 and 180 <= elapsed() < 260 and (u32(0xa49e8) & 0x1fffff) == 1103452
        wait(menu, 170)
        tap("ff")
        tap("Q")
        for i, label in enumerate(routes):
            if i:
                tap("E")
                wait(menu, 10)
            wait(lambda: elapsed() >= 266, 5)
            play(label)
    finally:
        if ram is not None:
            ram.close()
        if proc.poll() is None:
            try:
                if hwnd and owner(hwnd) == proc.pid:
                    for k in list(held):
                        key(k, False)
                    user.PostMessageW(W.HWND(hwnd), 0x10, 0, 0)
            finally:
                try:
                    proc.wait(4)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("portable", "cue", "out"):
        parser.add_argument(name, type=Path)
    parser.add_argument("routes", nargs="+", choices=("84", "79", "78", "74", "lift", "walls", *GUN_ROUTES))
    args = parser.parse_args()
    require(len(set(args.routes)) == len(args.routes), "Repeated route")
    run(args.portable.resolve(strict=True), args.cue.resolve(strict=True), args.out, args.routes)
