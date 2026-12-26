"""Offline 4x inference for xinntao's compact Real-ESRGAN general models.

Weights stay outside the project. Architecture follows the published SRVGGNetCompact
layout. Film mode blends the two general models, without temporal interpolation.
"""
from pathlib import Path
import hashlib

import numpy as np
import torch
from torch import nn
import torch.nn.functional as F

MODELS = {
    "realesr-general-x4v3": "8dc7edb9ac80ccdc30c3a5dca6616509367f05fbc184ad95b731f05bece96292",
    "realesr-general-wdn-x4v3": "1641f8c4464b9f097c9fdda5589273713f67cf59f3d909e0bd688f0cee269dca",
}


def weights(folder, name):
    path = Path(folder) / f"{name}.pth"
    with path.open("rb") as f:
        if hashlib.file_digest(f, "sha256").hexdigest() != MODELS[name]:
            raise ValueError(f"Unrecognized weights for {name}")
        f.seek(0)
        return torch.load(f, map_location="cpu", weights_only=True)["params"]


class Restore:
    def __init__(self, folder, strength=0.4, device="cuda"):
        if not 0 <= strength <= 1:
            raise ValueError("Strength must be in [0, 1]")
        torch.set_num_threads(1)
        self.device = torch.device(device)
        self.dtype = torch.float16 if self.device.type == "cuda" else torch.float32
        if self.device.type == "cuda":
            torch.backends.cudnn.benchmark = False
        strong, mild = (weights(folder, name) for name in MODELS)
        model = nn.Sequential()
        layers = []
        for layer in range(33):
            layers.extend([nn.Conv2d(64 if layer else 3, 64, 3, padding=1), nn.PReLU(64)])
        layers.append(nn.Conv2d(64, 48, 3, padding=1))
        model.add_module("body", nn.Sequential(*layers))
        model.load_state_dict({k: torch.lerp(mild[k], w, strength) for k, w in strong.items()})
        model.add_module("shuffle", nn.PixelShuffle(4))
        self.net = model.eval().to(device=self.device, dtype=self.dtype,
                                   memory_format=torch.channels_last)

    @torch.inference_mode()
    def __call__(self, rgb, scale=4):
        if scale not in (2, 4) or rgb.ndim != 4 or rgb.shape[3] != 3 or rgb.dtype != np.uint8:
            raise ValueError("Use a uint8 NHWC RGB batch and scale 2 or 4")
        h, w = rgb.shape[1:3]
        if not 1 <= h <= 1024 or not 1 <= w <= 2048 or rgb.shape[0] * h * w > 2400000:
            raise ValueError("Split the input into smaller tiles or batches")
        t = torch.from_numpy(np.ascontiguousarray(rgb)).permute(0, 3, 1, 2)
        t = t.to(device=self.device, dtype=self.dtype).div_(255)
        # Replicate the edges so the network never sees black padding at a film border.
        pad = 10
        t = F.pad(t, (pad,) * 4, mode="replicate").contiguous(memory_format=torch.channels_last)
        out = self.net(t).add_(F.interpolate(t, scale_factor=4, mode="nearest"))
        out = out[:, :, pad * 4:(h + pad) * 4, pad * 4:(w + pad) * 4]
        if scale == 2:
            out = F.avg_pool2d(out, 2, 2)
        out = out.clamp_(0, 1).mul_(255).round_().to(torch.uint8)
        return out.permute(0, 2, 3, 1).contiguous().cpu().numpy()
