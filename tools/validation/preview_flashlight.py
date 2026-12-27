"""Write a dry on/off preview from the same compiled mixer used in game."""
import argparse
import ctypes
from pathlib import Path
import sys
import wave


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mixer", type=Path, help="Shared library built from flashlight_sfx.c")
    parser.add_argument("output", type=Path, help="New .wav file")
    args = parser.parse_args()
    if sys.byteorder != "little":
        parser.error("Use a little-endian host for PCM export")
    lib = ctypes.CDLL(str(args.mixer.resolve(strict=True)))
    lib.flashlight_sfx_start.argtypes = [ctypes.c_bool]
    lib.flashlight_sfx_mix.argtypes = [ctypes.POINTER(ctypes.c_int16), ctypes.c_int]
    for func in (lib.flashlight_sfx_init, lib.flashlight_sfx_start, lib.flashlight_sfx_mix):
        func.restype = None
    lib.flashlight_sfx_init()
    rate = 44100
    with args.output.open("xb") as file, wave.open(file, "wb") as out:
        out.setparams((2, 2, rate, 0, "NONE", "not compressed"))
        out.writeframes(bytes(rate // 5 * 4))
        for on in (True, False):
            stereo = (ctypes.c_int16 * (rate * 2))()
            lib.flashlight_sfx_start(on)
            lib.flashlight_sfx_mix(stereo, rate)
            out.writeframes(bytes(stereo))


if __name__ == "__main__":
    main()
