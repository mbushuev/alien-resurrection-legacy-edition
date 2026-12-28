"""Motion-informed intro reconstruction at the native field cadence.

Use with fmv_intro_trial. No downloads. See the experiment log for the
two exact upstream TFDAT Python modules required for the temporal pass.
"""
import hashlib
import sys
import time

import torch
import torch.nn.functional as F
from spandrel import ModelLoader


HASHES = {
    "debink.pth": "5039db3caa6f63fa5d519c7c5863924b71cad8b5888b7bf03d619b196f881ff9",
    "medium.pth": "c1a4395b6d34ffa86b1c6e8a443d32ccaba7a53fabf600f7c17d804cc8156b46",
    "tfdat_arch.py": "67a02915e7278a787e2c840bff3fd7afc41f18968971d7145d801650a78ba3f5",
    "arch_util.py": "8ed9feee4843917cddb0656aa916154081e866664426795e1e3d403fe07bce58",
}


def checked(path):
    if hashlib.sha256(path.read_bytes()).hexdigest() != HASHES[path.name]:
        raise ValueError(f"Unexpected version of {path.name}")
    return path


def temporal_model(folder):
    # A private import namespace avoids shadowing installed 'models' packages.
    from types import ModuleType
    directory = folder.resolve()/"models"
    for filename in ("tfdat_arch.py", "arch_util.py"):
        checked(directory/filename)
    package = ModuleType("_intro_tfdat")
    package.__path__ = [str(directory)]
    sys.modules[package.__name__] = package
    from _intro_tfdat.tfdat_arch import TFDAT

    w = torch.load(checked(folder/"debink.pth"), map_location="cpu", weights_only=True)
    state = w.get("params_ema", w)
    model = TFDAT(num_in_ch=3, num_out_ch=3, scale=1, clip_size=5,
                  embed_dim=state["conv_first.weight"].shape[0], num_groups=4,
                  depth_per_group=3, num_heads=4, window_size=8, ffn_expansion_ratio=2.,
                  aim_reduction_ratio=8, drop_path_rate=0.1, upsampler_type="transpose+conv",
                  flow_base_ch=32)
    result = model.load_state_dict(state)
    if result.missing_keys or result.unexpected_keys:
        raise ValueError(str(result))
    return model.eval().cuda()


def luminance(x):
    return x[:, :1]*.299 + x[:, 1:2]*.587 + x[:, 2:]*.114


def smooth(x, size=3):
    return F.avg_pool2d(x, size, stride=1, padding=size//2, count_include_pad=False)


def up(x):
    return F.interpolate(x, scale_factor=4, mode="bilinear", align_corners=False)


def peak(x):
    return F.max_pool2d(x, 3, 1, 1)


def ramp(x, low, high):
    t = ((x-low)/(high-low)).clamp(0, 1)
    return t*t*(3-2*t)


def recover(input_rgb, clean, temporal):
    # TFDAT was trained on a different codec. Use its aligned detail, not
    # its colour grade. Retain the PSNR model's stable low frequencies.
    a = luminance(input_rgb)
    b = luminance(temporal)
    c = luminance(clean)
    source_detail, prediction = a-smooth(a), b-smooth(b)
    # Agreeing edges can be much stronger than a fixed residual cap.
    # Require local energy in both signals. Noise on flat walls should
    # never become texture, even in blocks where no other signal exists.
    correlation = smooth(source_detail*prediction)
    power = smooth(source_detail.square()+prediction.square())
    confidence = ramp((2*correlation)/(power+.00009), .26, .86)
    support = ramp(smooth(peak(c)+peak(-c)), .02, .17)
    weight = (.23+.25*support)*confidence
    residual = b-c
    high = residual-smooth(residual, 5)
    delta = high.clamp(-.088, .088)*weight
    return (clean+delta).clamp(0, 1)


def resolve(clean, edsr, span=None):
    # Permit steeper edges only where present in the low-resolution image.
    # Never exceed the local extrema of the restored RGB channels.
    base = up(clean)
    upper = up(peak(clean))
    lower = -up(peak(-clean))
    support = ramp(luminance(upper-lower), .032, .31)
    tolerance = .022 + .154*support
    delta = (edsr-base).clamp(-tolerance, tolerance)
    y = base+(.73+.16*support)*delta
    if span is not None:
        # Only band-limited luma, with bounded local contribution. Retain
        # the same shadow colour and avoid importing single-image grain.
        diff = luminance(span.float())-luminance(base)
        band = (.35*diff+.65*smooth(diff, 3))-smooth(diff, 13)
        # Keep the new estimate close to the source even on sharp diagonals.
        motion_detail = band.clamp(-.135, .135)
        amount = .72*ramp(luminance(upper-lower), .023, .20)
        y = y+amount*(motion_detail-.60*luminance(y-base))
    return y.minimum(upper).maximum(lower).clamp_(0, 1)


def stable_patches(current, movement_rgb, adjacent):
    # Reuse a little history on idle surfaces. Confidence uses the local
    # input difference AND the proposed output, so a moving contour,
    # exposure change or cut cannot drag its old enhancement along.
    movement = smooth(movement_rgb.abs().mean(dim=1, keepdim=True))
    weight = .52*(1-ramp(movement, .003, .026))
    difference = adjacent-current
    weight *= 1-ramp(difference.abs().amax(dim=1, keepdim=True), .014, .052)
    return current+weight*difference


@torch.inference_mode()
def detail_batches(raw, positions, indices, folder, denoise, edsr, batch_size, use_span):
    temporal = temporal_model(folder)
    if use_span:
        params = torch.load(checked(folder/"medium.pth"), map_location="cpu", weights_only=True)
        span = ModelLoader().load_from_state_dict(params).eval().cuda().half()
    history = None
    clock = time.monotonic()
    for i in range(0, len(indices), batch_size):
        batch = indices[i:i+batch_size]
        window = torch.from_numpy(raw[positions[batch]]).cuda().permute(0, 1, 4, 2, 3).contiguous().float()/255
        centre = window[:, 2].contiguous()
        clean = denoise(centre.half()).float().clamp_(0, 1)
        with torch.autocast("cuda", dtype=torch.float16):
            ref = temporal(window).float().clamp_(0, 1)
        restored = recover(centre, clean, ref)
        for j, index in enumerate(batch):
            target = restored[j:j+1]
            if history is not None and positions[index, 1] == history[0] == index-1:
                target.copy_(stable_patches(target, centre[j:j+1]-history[1], history[2]))
            history = (index, centre[j:j+1].clone(), target.clone())
        enlarged = edsr(restored)
        first = resolve(restored, enlarged)
        second = resolve(restored, enlarged, span(restored.half())) if use_span else None
        yield first, second
        if i % (batch_size*40) == 0:
            print(i, len(indices), round(time.monotonic()-clock, 2), flush=True)
