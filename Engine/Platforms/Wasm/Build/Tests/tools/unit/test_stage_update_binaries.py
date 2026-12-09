"""stage update-binaries: the file-set rule, the new entry, and a whole swap in a temporary stage."""

import hashlib
import json
from pathlib import Path

import pytest
import wasm_builder as w

from uewasm.__main__ import main
from uewasm.lib.manifest import PIECE_BYTES, FileHashes, hash_file
from uewasm.lib.stage import binary_config
from uewasm.lib.wasm_binary import code_hash
from uewasm.stage.binaries import built_for_stage, file_set_problems, listed_binaries, updated_entry


@pytest.mark.parametrize(
    ("name", "config"),
    [
        ("Lyra.wasm", "Development"),
        ("Lyra.js", "Development"),
        ("Lyra-Wasm-Shipping.wasm", "Shipping"),
        ("Lyra-Wasm-Test.js", "Test"),
        ("My-Game.wasm", "Development"),
    ],
)
def test_the_config_a_binary_name_says(name: str, config: str) -> None:
    assert binary_config(name) == config


def test_listed_binaries_are_the_projects_scripts_and_modules() -> None:
    entries: list[dict[str, object]] = [
        {"url": "Lyra/Binaries/Wasm/Lyra.wasm"},
        {"url": "Lyra/Binaries/Wasm/Lyra.js"},
        {"url": "Lyra/Binaries/Wasm/Lyra.js.symbols"},
        {"url": "Lyra/Content/Paks/global.ucas"},
        {"url": "Other/Binaries/Wasm/Other.wasm"},
    ]
    assert sorted(listed_binaries(entries, "Lyra")) == ["Lyra.js", "Lyra.wasm"]


def test_only_the_stages_configurations_count() -> None:
    built = ["Lyra.wasm", "Lyra.js", "Lyra-Wasm-Shipping.wasm", "Lyra-Wasm-Shipping.js", "Lyra.js.symbols"]
    assert built_for_stage(built, ["Lyra-Wasm-Shipping.js", "Lyra-Wasm-Shipping.wasm"]) == [
        "Lyra-Wasm-Shipping.js",
        "Lyra-Wasm-Shipping.wasm",
    ]


@pytest.mark.parametrize(
    ("built", "listed", "count"),
    [
        (["a.js", "a.wasm"], ["a.js", "a.wasm"], 0),
        (["a.js", "a.wasm", "a.worker.js"], ["a.js", "a.wasm"], 1),
        (["a.wasm"], ["a.js", "a.wasm"], 1),
    ],
    ids=["same", "new file", "missing file"],
)
def test_file_set_problems(built: list[str], listed: list[str], count: int) -> None:
    assert len(file_set_problems(built, listed)) == count


def test_the_new_entry_drops_br_and_keeps_tags() -> None:
    entry: dict[str, object] = {"url": "a.wasm", "size": 1, "sha256": "0", "pieces": ["0"], "br": 9, "tier": "forward"}
    fresh = updated_entry(entry, FileHashes(5, "f" * 64, ("f" * 64,)), code="c" * 64)
    assert fresh == {
        "url": "a.wasm",
        "size": 5,
        "sha256": "f" * 64,
        "pieces": ["f" * 64],
        "tier": "forward",
        "code": "c" * 64,
    }


def test_pieces_cover_the_file_in_contract_sized_slices(tmp_path: Path) -> None:
    data = b"x" * (PIECE_BYTES + 3)
    path = tmp_path / "big.bin"
    path.write_bytes(data)
    hashes = hash_file(path)
    assert hashes.size == len(data)
    assert hashes.sha256 == hashlib.sha256(data).hexdigest()
    assert hashes.pieces == (hashlib.sha256(data[:PIECE_BYTES]).hexdigest(), hashlib.sha256(b"xxx").hexdigest())


def test_an_empty_file_has_one_empty_piece(tmp_path: Path) -> None:
    (tmp_path / "empty").write_bytes(b"")
    assert hash_file(tmp_path / "empty").pieces == (hashlib.sha256(b"").hexdigest(),)


OLD_WASM = w.module(w.types(([], [])), w.functions(0), w.code(w.body([], b"\x0b")))
NEW_WASM = w.module(w.types(([], [])), w.functions(0), w.code(w.body([], b"\x01\x0b")))


def make_stage(tmp_path: Path) -> tuple[Path, Path]:
    project = tmp_path / "Lyra" / "Lyra.uproject"
    built = project.parent / "Binaries" / "Wasm"
    built.mkdir(parents=True)
    (built / "Lyra.wasm").write_bytes(NEW_WASM)
    (built / "Lyra.js").write_text("same script")
    (built / "Lyra-Wasm-Shipping.wasm").write_bytes(b"another configuration")
    stage = tmp_path / "Stage"
    staged = stage / "Lyra" / "Binaries" / "Wasm"
    staged.mkdir(parents=True)
    (staged / "Lyra.wasm").write_bytes(OLD_WASM)
    (staged / "Lyra.wasm.br").write_bytes(b"stale")
    (staged / "Lyra.js").write_text("same script")
    entries = [
        {"url": f"Lyra/Binaries/Wasm/{name}", **entry_for(staged / name), "br": 5} for name in ("Lyra.js", "Lyra.wasm")
    ] + [{"url": "Lyra/Content/Paks/global.ucas", "size": 0, "sha256": "0" * 64, "pieces": ["0" * 64]}]
    (stage / "wasm-cache.json").write_text(json.dumps(entries))
    return project, stage


def entry_for(path: Path) -> dict[str, object]:
    hashes = hash_file(path)
    return {"size": hashes.size, "sha256": hashes.sha256, "pieces": list(hashes.pieces)}


def update(project: Path, stage: Path) -> int:
    return main(["stage", "update-binaries", "--project", str(project), "--stage", str(stage)])


def test_a_code_only_rebuild_is_swapped_in(tmp_path: Path) -> None:
    project, stage = make_stage(tmp_path)
    assert update(project, stage) == 0
    staged = stage / "Lyra" / "Binaries" / "Wasm"
    assert (staged / "Lyra.wasm").read_bytes() == NEW_WASM
    assert not (staged / "Lyra.wasm.br").exists()
    entries = {e["url"]: e for e in json.loads((stage / "wasm-cache.json").read_text())}
    wasm = entries["Lyra/Binaries/Wasm/Lyra.wasm"]
    assert wasm == {"url": wasm["url"], **entry_for(staged / "Lyra.wasm"), "code": code_hash(NEW_WASM)}
    assert entries["Lyra/Binaries/Wasm/Lyra.js"]["br"] == 5  # unchanged files keep their .br
    assert (stage / "wasm-cache.json").read_text().count("\n") == len(entries) + 2  # "[", one line each, "]"
    assert update(project, stage) == 0  # a second run finds nothing to do


def test_a_stage_without_its_list_is_a_setup_error(tmp_path: Path) -> None:
    project, stage = make_stage(tmp_path)
    (stage / "wasm-cache.json").unlink()
    assert update(project, stage) == 2


def test_a_build_the_stage_does_not_list_changes_nothing(tmp_path: Path) -> None:
    project, stage = make_stage(tmp_path)
    (project.parent / "Binaries" / "Wasm" / "Lyra.worker.js").write_text("new")
    before = (stage / "wasm-cache.json").read_text()
    assert update(project, stage) == 1
    assert (stage / "wasm-cache.json").read_text() == before
    assert (stage / "Lyra" / "Binaries" / "Wasm" / "Lyra.wasm").read_bytes() == OLD_WASM


def test_the_kill_switch_lists_no_binaries(tmp_path: Path) -> None:
    project, stage = make_stage(tmp_path)
    (stage / "wasm-cache.json").write_text('{"sw": "off"}')
    assert update(project, stage) == 1
