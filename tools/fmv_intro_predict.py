"""Private native-rate US intro test. Stage 1 prepares luma predictions from D and MDEC."""
import argparse
import hashlib
from pathlib import Path
import subprocess
import sys
import time

if sys.path[0] == str(Path(__file__).resolve().parent):
    sys.path.append(sys.path.pop(0))

import numpy as np
from prepare_fmv import ff

SOURCE = "9fe252d60b8889fa10dc9e2530152f821fcb2c27b3dab05832839ef4ef1ccd13"
D = "46eda2dc9b98b033dc5aac3810a716d2126748e135528e0eccb28ab9dc5c11c7"
RRDB = "4fa0d38905f75ac06eb49a7951b426670021be3018265fd191d2125df9d682f1"
N, H, W = 3336, 640, 1280


def check(path, expected):
    digest = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(2**20), b""):
            digest.update(chunk)
    if digest.hexdigest() != expected:
        raise ValueError(f"Unexpected input {path}")


def original(exe, path):
    check(path, SOURCE)
    rgb = ff(exe, "-v", "error", "-i", path, "-map", "0:v:0", "-fps_mode", "passthrough",
             "-pix_fmt", "rgb24", "-f", "rawvideo", "-").stdout
    return np.frombuffer(rgb, np.uint8).reshape(N, H//4, W//4, 3)


def baseline(exe, path, batch, *, planar=False, expected=D):
    check(path, expected)
    command = [exe, "-hide_banner", "-nostdin", "-v", "error", "-xerror", "-threads", "4",
               "-i", path, "-an", "-vf", f"trim=start_frame=8:end_frame={N+8}",
               "-fps_mode", "passthrough", "-pix_fmt", "yuv420p" if planar else "rgb24",
               "-f", "rawvideo", "-"]
    with subprocess.Popen(command, stdout=subprocess.PIPE) as p:
        try:
            for i in range(0, N, batch):
                k = min(N-i, batch)
                shape = (k, W*H*3//2) if planar else (k, H, W, 3)
                data = p.stdout.read(int(np.prod(shape)))
                yield i, np.frombuffer(data, np.uint8).reshape(shape)
            if p.stdout.read(1) or p.wait():
                raise RuntimeError("Bad decoded baseline")
        finally:
            if p.poll() is None:
                p.terminate()


def predict(args):
    import torch
    from spandrel import ModelLoader

    check(args.weights, RRDB)
    raw = original(args.ffmpeg, args.intro)
    state = torch.load(args.weights, map_location="cpu", weights_only=True)
    net = ModelLoader().load_from_state_dict(state.get("params_ema", state)).model
    net = net.eval().half().to("cuda", memory_format=torch.channels_last)
    # D stabilises colour and dark backgrounds. Reintroduce some raw
    # luminance before the GAN so the signal lost in D is still available.
    def tensor(frames):
        return torch.from_numpy(frames.copy()).cuda().permute(0, 3, 1, 2).float()/255.

    def grey(x):
        return x[:, :1]*.299 + x[:, 1:2]*.587 + x[:, 2:]*.114

    start = time.perf_counter()
    with args.output.open("xb") as file, torch.inference_mode():
        for i, batch in baseline(args.ffmpeg, args.baseline, args.batch):
            clean = torch.nn.functional.avg_pool2d(tensor(batch), 4, 4)
            residual = tensor(raw[i:i+len(batch)])-clean
            x = clean + .12*residual + .18*grey(residual)
            out = net(x.clamp_(0, 1).half().contiguous(memory_format=torch.channels_last))
            y = grey(out.float().clamp_(0, 1))
            if not torch.isfinite(y).all():
                raise FloatingPointError(i)
            y.mul_(255).round_().byte().cpu().numpy().tofile(file)
            if i % (args.batch * 30) == 0:
                print(i, N, round(time.perf_counter()-start, 2), flush=True)
    if args.output.stat().st_size != N*W*H:
        raise ValueError("Incomplete luma file")
    print("seconds", round(time.perf_counter()-start, 2))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("intro", type=Path)
    parser.add_argument("baseline", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--weights", type=Path, required=True)
    parser.add_argument("--batch", type=int, choices=range(1, 11), default=6)
    parser.add_argument("--ffmpeg", default="ffmpeg")
    predict(parser.parse_args())
