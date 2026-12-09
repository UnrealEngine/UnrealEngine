"""The page settings in host-contract.json match what UAT writes into the page."""

import os
import re
from pathlib import Path

import pytest

from uewasm.lib import contract

UAT_SOURCE = os.environ.get("UE_WASM_UAT_SOURCE", "")


@pytest.mark.skipif(not Path(UAT_SOURCE).is_file(), reason="set UE_WASM_UAT_SOURCE to WasmPlatform.Automation.cs")
def test_settings_match_uat_meta_table() -> None:
    source = Path(UAT_SOURCE).read_text(encoding="utf-8")
    uat = dict(re.findall(r'\("(\w+)", "(ue-[\w-]+)",', source))
    ours = {
        s["setting"]: meta
        for meta, s in contract.load().raw["page"]["settings"].items()
        if "setting" in s and meta != "ue-query-args"
    }
    assert ours == uat
