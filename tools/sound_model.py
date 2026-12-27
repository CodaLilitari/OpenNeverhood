"""Local one-step inference for FlashSR. Load the owner's pinned weights offline."""
from contextlib import ExitStack
from importlib import import_module
from pathlib import Path
import sys
from unittest.mock import patch

from movies import digest

WEIGHTS = {
    "student_ldm.pth": "f5c373b8748327d69b923c3f2de802a2f5b07f3ede01a1c528a4e5f92ce34ff3",
    "sr_vocoder.pth": "3c3f030afc1cbf5d6c555cb5b895fdf61806e1237da19318f3d6a846943c0af3",
    "vae.pth": "7dbbea1f52832625a899344bfa91d48e7fd9499db95cf0b8e6d1ee065c3f4e09",
}
WINDOW = 245760


class Flash:
    def __init__(self, tree, folder, device="cuda"):
        paths = [Path(folder) / name for name in WEIGHTS]
        if any(digest(p) != WEIGHTS[p.name] for p in paths):
            raise ValueError("FlashSR weights differ from the pinned set")
        import torch
        self.torch = torch
        torch.set_num_threads(1)
        self.device = torch.device(device)
        sys.path.insert(0, str(Path(tree).resolve()))
        try:
            flash = import_module("FlashSR.FlashSR")
            vae = import_module("FlashSR.VAEWrapper")
            encoder = import_module("FlashSR.AudioSR.autoencoder")
        finally:
            sys.path.pop(0)
        # The upstream constructor normally allocates and copies all three
        # networks on the host. Use shape-only construction and read-only
        # checkpoint mappings during this single-threaded initialization.
        load = torch.load
        state = torch.nn.Module.load_state_dict

        def tensors(path, *args, **kwargs):
            if Path(path) not in paths:
                raise ValueError("Unexpected checkpoint")
            return load(path, weights_only=True, mmap=True, map_location="cpu")

        def assign(module, weights):
            return state(module, weights, strict=True, assign=True)

        def empty(factory):
            def construct(*args, **kwargs):
                with torch.device("meta"):
                    return factory(*args, **kwargs)
            return construct

        with ExitStack() as stack:
            stack.enter_context(patch.object(torch, "load", tensors))
            stack.enter_context(patch.object(torch.nn.Module, "load_state_dict", assign))
            # The VAE builds a spare vocoder and tries to move it to the CPU
            # before loading its weights. Keep that temporary module on meta.
            vocoder = encoder.get_vocoder
            stack.enter_context(patch.object(encoder, "get_vocoder",
                                             lambda cfg, device, bands: vocoder(cfg, "meta", bands)))
            for module, name in [(flash, "AudioSRUnet"), (vae, "AutoencoderKL"), (flash, "SRVocoder")]:
                stack.enter_context(patch.object(module, name, empty(getattr(module, name))))
            model = flash.FlashSR(*paths)
        self.model = model.to(self.device).eval()
        self.model.vae.to(self.device)

    def __call__(self, waveform, cutoff, seed):
        torch = self.torch
        torch.manual_seed(seed)
        if len(waveform) != WINDOW:
            raise ValueError("Expected a 5.12 s mono window")
        tensor = torch.as_tensor(waveform, dtype=torch.float32, device=self.device)[None, :]
        with torch.inference_mode():
            prediction = self.model(tensor, num_steps=1, lowpass_input=True, lowpass_cutoff_freq=int(cutoff))
        if prediction.shape != (1, WINDOW) or not torch.isfinite(prediction).all():
            raise ValueError("Invalid FlashSR output")
        return prediction[0].cpu().numpy()
