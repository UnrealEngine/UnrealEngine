"""stage lists: which staged files each list names, and the lists written for a whole stage."""

import json
from pathlib import Path

import pytest
import wasm_builder as w

from uewasm.__main__ import main
from uewasm.lib.manifest import hash_file, read_cache_list
from uewasm.lib.wasm_binary import code_hash
from uewasm.stage.lists import Listed, classify


@pytest.mark.parametrize(
    ("relative", "listed"),
    [
        ("Lyra/Content/Paks/global.ucas", Listed.MOUNT),
        ("Engine/Content/Internationalization/icudt.dat", Listed.MOUNT),
        ("Lyra/Binaries/Wasm/Lyra.wasm", Listed.BINARY),
        ("Lyra/Binaries/Wasm/Lyra.js", Listed.BINARY),
        ("Lyra/Binaries/Wasm/Lyra.js.symbols", Listed.NOT_LISTED),
        ("Lyra/Binaries/Wasm/Lyra.wasm.map", Listed.NOT_LISTED),
        ("Lyra/Content/Paks/global.ucas.br", Listed.NOT_LISTED),
        ("Lyra/Content/Paks/global.ucas.tmp", Listed.NOT_LISTED),
        ("Lyra/Saved/Logs/Lyra.log", Listed.NOT_LISTED),
        ("page/main.js", Listed.NOT_LISTED),
        ("service-worker/main.js", Listed.NOT_LISTED),
        ("shared/manifest.js", Listed.NOT_LISTED),
        ("index.html", Listed.NOT_LISTED),
        ("sw.js", Listed.NOT_LISTED),
        ("Manifest_UFSFiles_Wasm.txt", Listed.NOT_LISTED),
    ],
)
def test_how_a_staged_file_is_listed(relative: str, listed: Listed) -> None:
    assert classify(relative) is listed


WASM = w.module(w.types(([], [])), w.functions(0), w.code(w.body([], b"\x0b")))


def make_stage(tmp_path: Path) -> Path:
    stage = tmp_path / "Wasm"
    files = {
        "index.html": b"<!doctype html>",
        "sw.js": b"",
        "page/main.js": b"",
        "Manifest_NonUFSFiles_Wasm.txt": b"local paths",
        "Lyra/Binaries/Wasm/Lyra.wasm": WASM,
        "Lyra/Binaries/Wasm/Lyra.js": b"script",
        "Lyra/Binaries/Wasm/Lyra.js.symbols": b"names",
        "Lyra/Content/Paks/global.utoc": b"toc",
        "Lyra/Content/Paks/global.ucas": b"",
    }
    for relative, data in files.items():
        (stage / relative).parent.mkdir(parents=True, exist_ok=True)
        (stage / relative).write_bytes(data)
    return stage


def test_a_stage_gets_both_lists(tmp_path: Path) -> None:
    stage = make_stage(tmp_path)
    (stage / "wasm-cache.json.br").write_bytes(b"stale")
    assert main(["stage", "lists", "--stage", str(stage)]) == 0
    mounts = json.loads((stage / "wasm-manifest.json").read_text())
    assert mounts == [
        {"path": "/Lyra/Content/Paks/global.ucas", "url": "Lyra/Content/Paks/global.ucas", "size": 0},
        {"path": "/Lyra/Content/Paks/global.utoc", "url": "Lyra/Content/Paks/global.utoc", "size": 3},
    ]
    cached = {str(e["url"]): e for e in read_cache_list(stage / "wasm-cache.json") or []}
    assert sorted(cached) == [
        "Lyra/Binaries/Wasm/Lyra.js",
        "Lyra/Binaries/Wasm/Lyra.wasm",
        "Lyra/Content/Paks/global.ucas",
        "Lyra/Content/Paks/global.utoc",
    ]
    hashes = hash_file(stage / "Lyra/Binaries/Wasm/Lyra.wasm")
    assert cached["Lyra/Binaries/Wasm/Lyra.wasm"] == {
        "url": "Lyra/Binaries/Wasm/Lyra.wasm",
        "size": hashes.size,
        "sha256": hashes.sha256,
        "pieces": list(hashes.pieces),
        "code": code_hash(WASM),
    }
    assert "code" not in cached["Lyra/Binaries/Wasm/Lyra.js"]
    assert not (stage / "wasm-cache.json.br").exists()


def test_a_second_run_lists_the_same_files(tmp_path: Path) -> None:
    stage = make_stage(tmp_path)
    assert main(["stage", "lists", "--stage", str(stage)]) == 0
    first = (stage / "wasm-cache.json").read_text(), (stage / "wasm-manifest.json").read_text()
    assert main(["stage", "lists", "--stage", str(stage)]) == 0
    assert ((stage / "wasm-cache.json").read_text(), (stage / "wasm-manifest.json").read_text()) == first


def test_a_missing_stage_is_a_setup_error(tmp_path: Path) -> None:
    assert main(["stage", "lists", "--stage", str(tmp_path / "none")]) == 2
