"""Small CUDA inference adapter for the MMagic RealBasicVSR 4x EMA weights.

Architecture: Chan et al., CVPR 2022, https://arxiv.org/abs/2111.12704
Checkpoint layout: https://github.com/open-mmlab/mmagic/tree/main/configs/real_basicvsr
No package installation or dynamic model code. Input is a single RGB shot.
"""
import hashlib

import torch
import torch.nn.functional as F

CHECKPOINT = "0e2ff2070a160bf19b26c194f82a0ee2ca8c6c4395a2bf927c768de048f156c1"


def resize(x, scale):
    return F.interpolate(x, scale_factor=scale, mode="bilinear", align_corners=False)


def sample(x, offsets, border=False):
    """Offsets are in source pixels. Always compute grid positions in float."""
    h, w = x.shape[-2:]
    yy, xx = torch.meshgrid(torch.arange(h, device=x.device), torch.arange(w, device=x.device),
                            indexing="ij")
    gx = (xx + offsets[:, 0].float()) * (2 / (w-1)) - 1
    gy = (yy + offsets[:, 1].float()) * (2 / (h-1)) - 1
    result = F.grid_sample(x.float(), torch.stack((gx, gy), dim=-1),
                           padding_mode="border" if border else "zeros", align_corners=True)
    return result.to(x.dtype, memory_format=torch.channels_last)


class VideoSR:
    def __init__(self, path):
        if hashlib.sha256(path.read_bytes()).hexdigest() != CHECKPOINT:
            raise ValueError("Expected the MMagic RealBasicVSR 300k wogan checkpoint")
        raw = torch.load(path, weights_only=True, map_location="cpu")["state_dict"]
        self.w = {}
        for key, tensor in raw.items():
            if key.startswith("generator_ema."):
                k = key.removeprefix("generator_ema.").removeprefix("basicvsr.")
                self.w[k] = tensor.cuda().half().contiguous(
                    memory_format=torch.channels_last if tensor.ndim == 4 else torch.contiguous_format)

    def conv(self, key, x):
        weight = self.w[key+".weight"]
        return F.conv2d(x, weight, self.w[key+".bias"], padding=weight.shape[-1]//2)

    def blocks(self, prefix, x):
        x = F.leaky_relu_(self.conv(prefix+".main.0", x), 0.1)
        for n in range(20):
            name = f"{prefix}.main.2.{n}"
            residual = self.conv(name+".conv2", F.relu_(self.conv(name+".conv1", x)))
            x = residual.add_(x)
        return x

    def flow(self, clip):
        """SPyNet motion in both directions. Keep pairs in temporal order."""
        h, w = clip.shape[-2:]
        scaled = (32*((h+31)//32), 32*((w+31)//32))
        x = F.interpolate(clip, size=scaled, mode="bilinear", align_corners=False)
        levels = [(x-self.w["spynet.mean"]) / self.w["spynet.std"]]
        for _ in range(5):
            levels.append(F.avg_pool2d(levels[-1], 2))
        motion = None
        for n, level in enumerate(reversed(levels)):
            h0, w0 = level.shape[-2:]
            a, b = torch.cat((level[:-1], level[1:])), torch.cat((level[1:], level[:-1]))
            if motion is None:
                motion = a.new_zeros((len(a), 2, h0, w0))
            else:
                motion = F.interpolate(motion, scale_factor=2, mode="bilinear", align_corners=True) * 2
            features = torch.cat((a, sample(b, motion, True), motion), dim=1)
            for layer in range(5):
                features = self.conv(f"spynet.basic_module.{n}.basic_module.{layer}.conv", features)
                if layer < 4:
                    features.relu_()
            motion += features
        motion = F.interpolate(motion.float(), size=(h, w), mode="bilinear", align_corners=False)
        motion[:, 0] *= w/scaled[1]
        motion[:, 1] *= h/scaled[0]
        return motion.chunk(2)

    def propagate(self, x, motion, backward):
        count, _, h, w = x.shape
        history = x.new_zeros(1, 64, h, w)
        states = [None] * count
        for step in range(count):
            i = count-1-step if backward else step
            if step:
                j = i if backward else i-1
                history = sample(history, motion[j:j+1])
            stacked = torch.cat((x[i:i+1], history), dim=1).contiguous(memory_format=torch.channels_last)
            history = self.blocks("backward_resblocks" if backward else "forward_resblocks", stacked)
            states[i] = history
        return torch.cat(states)

    def decode(self, a, b, x):
        features = F.leaky_relu_(self.conv("fusion", torch.cat((a, b), 1)), 0.1)
        for n in (1, 2):
            features = self.conv(f"upsample{n}.upsample_conv", features)
            features = F.leaky_relu_(F.pixel_shuffle(features, 2), 0.1)
        features = F.leaky_relu_(self.conv("conv_hr", features), 0.1)
        return self.conv("conv_last", features).float() + resize(x.float(), 4)

    def restore(self, raw):
        if not len(raw):
            raise ValueError("Empty clip")
        x = torch.from_numpy(raw).cuda().permute(0, 3, 1, 2).half() / 255
        clean = x + self.conv("image_cleaning.1", self.blocks("image_cleaning.0", x))
        back, ahead = self.flow(clean) if len(clean) > 1 else (None, None)
        left = self.propagate(clean, back, True)
        right = self.propagate(clean, ahead, False)
        images = torch.cat([self.decode(left[i:i+3], right[i:i+3], clean[i:i+3])
                            for i in range(0, len(x), 3)])
        return images.clamp_(0, 1)
