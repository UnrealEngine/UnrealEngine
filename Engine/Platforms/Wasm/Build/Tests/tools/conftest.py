"""Lets tests in the subfolders import the helpers next to this file (wasm_builder)."""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
