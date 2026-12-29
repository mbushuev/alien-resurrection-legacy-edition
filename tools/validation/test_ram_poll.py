"""Synthetic MIPS wait loops, including cases with observable side effects."""
import sys
from pathlib import Path
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from recomp import FuncEmitter, decode

BASE = 0x80001000


def recognized(words, extra=(), delay=()):
    mem = dict(zip(range(BASE, BASE + 16, 4), words))
    emitter = FuncEmitter(SimpleNamespace(exe=SimpleNamespace(word=mem.__getitem__)),
                          SimpleNamespace(insns=mem))
    return emitter.ram_poll(decode(words[2], BASE + 8), {BASE, *extra}, set(delay))


def test_ram_poll():
    # lw r4,-8(r5) / nop / beq r4,r6,-3 / nop
    plain = [0x8ca4fff8, 0, 0x1086fffd, 0]
    assert recognized(plain) == "R(5) + 0xFFFFFFF8u"
    assert recognized([plain[0], 0, 0x1486fffd, 0])
    for offset in (4, 8, 12):
        assert not recognized(plain, extra=[BASE + offset])
    assert not recognized(plain, delay=[BASE])
    for k, op in [(0, 0x8c84fff8), (0, 0xaca4fff8), (0, 0x8ca0fff8),
                  (1, 0x24840001), (2, 0x1086fffc), (2, 0x10a6fffd), (3, 0x24840001)]:
        other = plain.copy()
        other[k] = op
        assert not recognized(other)


if __name__ == "__main__":
    test_ram_poll()
    print("PASS poll recognition")
