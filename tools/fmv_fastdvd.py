"""Inference for M. Tassano et al., FastDVDnet (CVPR 2020).
https://github.com/m-tassano/fastdvdnet • https://arxiv.org/abs/1907.01361
Accept only the published model.pth. Five-frame RGB input, 8-bit sigma.
"""
import hashlib

import torch
import torch.nn.functional as F


class FastDVD:
    def __init__(self, path):
        if hashlib.sha256(path.read_bytes()).hexdigest() != "9d9d8413c33e3d9d961d07c530237befa1197610b9d60602ff42fd77975d2a17":
            raise ValueError("Expected FastDVDnet model.pth")
        params = torch.load(path, weights_only=True, map_location="cpu")
        self.layers = {}
        # Fold the fixed inference batch normalizations into the kernels.
        for key, weight in params.items():
            if weight.ndim != 4:
                continue
            prefix, index, _ = key.rsplit(".", 2)
            norm = prefix + "." + str(int(index)+1) + "."
            bias = None
            if norm + "running_var" in params:
                gain = params[norm+"weight"] * (params[norm+"running_var"] + 1e-5).rsqrt()
                weight = weight * gain.view(-1, 1, 1, 1)
                bias = (params[norm+"bias"] - gain * params[norm+"running_mean"]).cuda().half()
            self.layers[key[:-7]] = (weight.cuda().half().contiguous(memory_format=torch.channels_last), bias)

    def triplet(self, stage, a, b, c, noise):
        def layer(x, name, stride=1, groups=1):
            kernel, bias = self.layers[f"module.temp{stage}.{name}"]
            z = F.conv2d(x, kernel, bias, stride=stride, groups=groups, padding=1)
            return z.relu_() if bias is not None else z

        def pair(x, key):
            return layer(layer(x, key+".0"), key+".3")

        def compress(x, n):
            key = f"downc{n}.convblock"
            return pair(layer(x, key+".0", stride=2), key+".3.convblock")

        def expand(x, n):
            key = f"upc{n}.convblock"
            return F.pixel_shuffle(layer(pair(x, key+".0.convblock"), key+".1"), 2)

        x = torch.cat((a, noise, b, noise, c, noise), 1).contiguous(memory_format=torch.channels_last)
        fine = layer(layer(x, "inc.convblock.0", groups=3), "inc.convblock.3")
        mid = compress(fine, 0)
        coarse = compress(mid, 1)
        estimate = expand(mid + expand(coarse, 2), 1)
        return b - pair(fine + estimate, "outc.convblock")

    def __call__(self, frames, sigma):
        noise = frames.new_full((len(frames), 1, *frames.shape[-2:]), sigma/255)
        y = [self.triplet(1, *frames[:, j:j+3].unbind(1), noise) for j in range(3)]
        return self.triplet(2, *y, noise).float().clamp_(0, 1)
