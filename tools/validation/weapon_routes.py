"""Disc sections that load each first-person weapon and matching test inputs."""
from check_combat import CLIPS

# Section word and local level tick at the first fixture write (refresh 1850).
LOADOUT = ((0x807, 255), (0x807, 255), (0x807, 255), (0x807, 255),
           (0x20b, 324), (0x706, 269), (0x302, 311), (0x209, 266))
GUN_ROUTES = tuple(f"gun{i}" for i in range(8)) + ("tap6",)


def pulses(short):
    # Offset from first R1, duration in refreshes.
    return ((0, 6), (96, 7), (192, 15), (288, 33), (402, 60)) if short else ((0, 632),)


def supply(ram, slot):
    import struct
    if slot:
        flags = 0x10000101 | (0x101 << slot)
        struct.pack_into("<I", ram, 0x11bcbc, flags)
        struct.pack_into("<H", ram, 0x11bcc4+2*slot, CLIPS[slot])
        struct.pack_into("<H", ram, 0x11bcd4+2*slot, 100)
