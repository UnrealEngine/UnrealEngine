# Copyright Epic Games, Inc. All Rights Reserved.

import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import torch
from torch import nn
from tokenizers import Tokenizer
from tokenizers.models import WordLevel
from transformers import BertConfig, PreTrainedTokenizerFast

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "Content" / "Python" / "kimodo"))
import kimodo_nf4


class TinyRotary(nn.Module):
    def __init__(self, config, device=None):
        super().__init__()
        self.register_buffer("inv_freq", torch.arange(config.hidden_size, device=device).float(), persistent=False)


class TinyEncoder(nn.Module):
    def __init__(self, config):
        super().__init__()
        self.config = config
        self.projection = nn.Linear(16, 8)
        self.rotary = TinyRotary(config)

    def forward(self, values):
        return self.projection(values)


class TinyWrapper:
    def __init__(self, model, tokenizer=None, pooling_mode="mean", max_length=16,
                 doc_max_length=16, skip_instruction=False):
        self.model = model
        self.tokenizer = tokenizer
        self.pooling_mode = pooling_mode
        self.max_length = max_length
        self.doc_max_length = doc_max_length
        self.skip_instruction = skip_instruction

    @staticmethod
    def _get_model_class(config_name, enable_bidirectional=True):
        return TinyEncoder


class KimodoNF4Tests(unittest.TestCase):
    # Quantizes two blocks containing all NF4 codebook values in order. Checks the exact packed nibble order
    # 0x01 through 0xEF and unit block scales, then requires dequantization to reproduce every original value exactly.
    def test_codebook_has_known_packed_order_and_exact_reconstruction(self):
        weights = kimodo_nf4.NF4_CODEBOOK.repeat(8).reshape(8, 16)
        packed, scales = kimodo_nf4.quantize_nf4(weights)
        expected = torch.tensor([0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF], dtype=torch.uint8).repeat(8)
        torch.testing.assert_close(packed, expected, rtol=0, atol=0)
        torch.testing.assert_close(scales, torch.ones(2), rtol=0, atol=0)
        restored = kimodo_nf4.dequantize_nf4(packed, scales, weights.shape, torch.float32)
        torch.testing.assert_close(restored, weights, rtol=0, atol=0)

    # Quantizes one codebook block scaled by two beside an all zero block. Requires independent scales of two
    # and zero, zero block bytes encoded as 0x77, and exact reconstruction of both blocks without cross contamination.
    def test_zero_blocks_and_independent_scales(self):
        weights = torch.cat((kimodo_nf4.NF4_CODEBOOK.repeat(4) * 2, torch.zeros(64))).reshape(8, 16)
        packed, scales = kimodo_nf4.quantize_nf4(weights)
        torch.testing.assert_close(scales, torch.tensor([2.0, 0.0]), rtol=0, atol=0)
        torch.testing.assert_close(packed[32:], torch.full((32,), 0x77, dtype=torch.uint8), rtol=0, atol=0)
        restored = kimodo_nf4.dequantize_nf4(packed, scales, weights.shape, torch.float32)
        torch.testing.assert_close(restored, weights, rtol=0, atol=0)

    # Attempts to quantize tensors with 1, 63, 64, 127, and 129 elements and requires ValueError for each.
    # These sizes violate the 128 element packing alignment, including a single complete 64 element NF4 block.
    def test_partial_blocks_are_rejected(self):
        for count in (1, 63, 64, 127, 129):
            with self.subTest(count=count), self.assertRaises(ValueError):
                kimodo_nf4.quantize_nf4(torch.zeros(1, count))

    # Converts a dense linear layer with exactly representable codebook weights and nonzero bias to NF4Linear.
    # For float32, float16, and bfloat16 inputs, requires the output to retain the input dtype and exactly match
    # the dense float32 calculation cast to that dtype, including the bias contribution.
    def test_linear_preserves_bias_and_input_dtype(self):
        dense = nn.Linear(16, 8)
        with torch.no_grad():
            dense.weight.copy_(kimodo_nf4.NF4_CODEBOOK.repeat(8).reshape(8, 16))
            dense.bias.copy_(torch.arange(8) / 8)
        quantized = kimodo_nf4.NF4Linear.from_linear(dense, torch.float32)
        values = torch.arange(32, dtype=torch.float32).reshape(2, 16) / 32
        for dtype in (torch.float32, torch.float16, torch.bfloat16):
            with self.subTest(dtype=dtype):
                inputs = values.to(dtype)
                actual = quantized(inputs)
                expected = dense(inputs.float()).to(dtype)
                self.assertEqual(actual.dtype, dtype)
                torch.testing.assert_close(actual, expected, rtol=0, atol=0)

    def make_cache(self, directory):
        torch.manual_seed(12345)
        config = BertConfig(hidden_size=16, num_attention_heads=2, num_hidden_layers=1, intermediate_size=32)
        config._name_or_path = "tiny-kimodo-fixture"
        wrapper = TinyWrapper(TinyEncoder(config))
        names = kimodo_nf4.quantize_model_nf4(wrapper.model, torch.float32)
        progress = []
        with patch.object(kimodo_nf4, "NF4_WEIGHTS_SHARD_TARGET_BYTES", 32):
            kimodo_nf4.save_nf4_llm2vec(wrapper, directory, names, torch.float32, progress.append)
        tokenizer = PreTrainedTokenizerFast(
            tokenizer_object=Tokenizer(WordLevel({"[UNK]": 0, "[EOS]": 1, "walk": 2}, unk_token="[UNK]")),
            unk_token="[UNK]", eos_token="[EOS]")
        tokenizer.save_pretrained(directory)
        config_path = Path(directory) / "config.json"
        saved_config = json.loads(config_path.read_text())
        saved_config["_name_or_path"] = config._name_or_path
        config_path.write_text(json.dumps(saved_config))
        self.assertEqual(progress[-1], 1.0)
        self.assertEqual(progress, sorted(progress))
        return wrapper

    # Saves a tiny quantized encoder and tokenizer to real cache files with forced small shards, then reloads them.
    # Requires identical model output and rotary frequencies, the original model name, left tokenizer padding,
    # and no remaining meta buffers. Save and load progress must be monotonic and end at full completion.
    def test_real_cache_shards_reload_values_and_rotary_buffers(self):
        with tempfile.TemporaryDirectory(prefix="kimodo_nf4_test_") as directory:
            original = self.make_cache(directory)
            progress = []
            reloaded = kimodo_nf4.load_nf4_llm2vec(TinyWrapper, directory, progress.append)
            values = torch.arange(32, dtype=torch.float32).reshape(2, 16) / 32
            torch.testing.assert_close(reloaded.model(values), original.model(values), rtol=0, atol=0)
            torch.testing.assert_close(reloaded.model.rotary.inv_freq, original.model.rotary.inv_freq, rtol=0, atol=0)
            self.assertEqual(reloaded.model.config._name_or_path, "tiny-kimodo-fixture")
            self.assertEqual(reloaded.tokenizer.padding_side, "left")
            self.assertEqual(progress[-1], 1.0)
            self.assertEqual(progress, sorted(progress))
            self.assertFalse(any(value.is_meta for value in reloaded.model.buffers()))

    # Creates a valid tiny NF4 cache, then independently corrupts its format version, block size, and shard list.
    # Each metadata error must raise ValueError. Restores the metadata and deletes a referenced weight shard,
    # which must make loading fail with OSError or ValueError rather than accepting an incomplete cache.
    def test_incompatible_or_incomplete_cache_fails(self):
        with tempfile.TemporaryDirectory(prefix="kimodo_nf4_test_") as directory:
            self.make_cache(directory)
            metadata_path = Path(directory) / kimodo_nf4.NF4_METADATA_FILE
            original = json.loads(metadata_path.read_text())
            for field, value in (("format_version", -1), ("block_size", 8), ("weight_shards", [])):
                with self.subTest(field=field):
                    metadata = dict(original)
                    metadata[field] = value
                    metadata_path.write_text(json.dumps(metadata))
                    with self.assertRaises(ValueError):
                        kimodo_nf4.load_nf4_llm2vec(TinyWrapper, directory)
            metadata_path.write_text(json.dumps(original))
            (Path(directory) / original["weight_shards"][0]).unlink()
            with self.assertRaises((OSError, ValueError)):
                kimodo_nf4.load_nf4_llm2vec(TinyWrapper, directory)


if __name__ == "__main__":
    unittest.main()
