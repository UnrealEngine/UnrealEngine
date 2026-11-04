# Copyright Epic Games, Inc. All Rights Reserved.

import sys
import unittest
from pathlib import Path

import torch
from torch import nn

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "Content" / "Python" / "kimodo"))
import kimodo_generate


class TinyDecoderLayer(nn.Module):
    def forward(self, values):
        return values + 1.0


class TinyTransformer(nn.Module):
    def __init__(self):
        super().__init__()
        self.layers = nn.ModuleList([TinyDecoderLayer(), TinyDecoderLayer()])

    def forward(self, values):
        for layer in self.layers:
            values = layer(values)
        return values


class TinyTextEncoder:
    def __init__(self):
        self.model = TinyTransformer()


class TinyCachedTextEncoder:
    def __init__(self):
        self._inner = TinyTextEncoder()


class KimodoGenerationProgressTest(unittest.TestCase):
    # 1. Install progress hooks on a tiny two-layer encoder and run two encoding calls.
    # 2. Verify quarter-step progress through completion and remove the hooks.
    def test_text_encoding_reports_decoder_layer_progress(self):
        text_encoder = TinyCachedTextEncoder()
        progress = []
        hook_handles = kimodo_generate._install_text_encoding_progress_hooks(
            text_encoder, 2, progress.append)
        try:
            text_encoder._inner.model(torch.zeros(1))
            text_encoder._inner.model(torch.zeros(1))
        finally:
            for hook_handle in hook_handles:
                hook_handle.remove()

        self.assertEqual(progress, [0.25, 0.5, 0.75, 1.0])

    # 1. Install encoder progress hooks and process four variations in one batch.
    # 2. Verify half-step and complete progress without counting each variation as another call.
    def test_batched_variations_complete_in_one_encoder_call(self):
        text_encoder = TinyCachedTextEncoder()
        progress = []
        hook_handles = kimodo_generate._install_text_encoding_progress_hooks(
            text_encoder, 1, progress.append)
        try:
            text_encoder._inner.model(torch.zeros(4, 1))
        finally:
            for hook_handle in hook_handles:
                hook_handle.remove()

        self.assertEqual(progress, [0.5, 1.0])

    # 1. Start diffusion after completed text encoding and iterate two diffusion steps.
    # 2. Verify the phase reset, zeroed progress, and subsequent half and full progress.
    def test_diffusion_resets_completed_text_encoding_progress(self):
        progress = [1.0]
        status_codes = [kimodo_generate.KIMODO_STATUS_ENCODING_TEXT]
        diffusion_progress = kimodo_generate._WorkerDiffusionProgress(
            total_segments=1,
            steps_per_segment=2,
            progress_cb=progress.append,
            cancel_cb=None,
            status_code_cb=status_codes.append)

        self.assertEqual(list(diffusion_progress([1, 0])), [1, 0])
        self.assertEqual(progress, [1.0, 0.0, 0.5, 1.0])
        self.assertEqual(
            status_codes,
            [
                kimodo_generate.KIMODO_STATUS_ENCODING_TEXT,
                kimodo_generate.KIMODO_STATUS_NONE,
            ])


if __name__ == "__main__":
    unittest.main()
