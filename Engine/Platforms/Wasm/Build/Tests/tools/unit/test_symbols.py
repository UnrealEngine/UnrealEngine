"""symbols: instruction matching between the debug and shipped .wasm, DWARF lines, and the .psym records."""

import hashlib
import subprocess
import sys
from pathlib import Path

import pytest
import wasm_builder as w

import uewasm
from uewasm.lib.wasm_binary import parse_module
from uewasm.symbols.cli import build_psym
from uewasm.symbols.code_map import CodeMap, NotSameLink
from uewasm.symbols.instructions import instruction_offsets
from uewasm.symbols.line_records import LineRecord
from uewasm.symbols.names import StaleSymbolMap, demangle, merge_names
from uewasm.symbols.psym import line_records

OUTER = w.body([], b"\x01\x10\x00\x0b")  # nop; call 0; end
# The same function as the debug link and the shipped link declare its locals: (i64, i32, i64) there,
# (i32, i64, i64) here, so local 0 there is local 1 here.
INNER_DEBUG = w.body([(1, w.I64), (1, w.I32), (1, w.I64)], b"\x01\x20\x00\x1a\x20\x02\x1a\x41\x80\x01\x1a\x0b")
INNER_SHIPPED = w.body([(1, w.I32), (2, w.I64)], b"\x01\x20\x01\x1a\x20\x02\x1a\x41\x80\x01\x1a\x0b")
NAMES = w.names({1: "Outer", 2: "Inner(int)"})


def tiny(inner: bytes, *extra: bytes) -> bytes:
    return w.module(w.types(([], [])), w.imports(("m", "f", 0)), w.functions(0, 0), w.code(OUTER, inner), *extra)


def dwarf_for(debug: bytes) -> bytes:
    """A DWARF 4 unit and line program: Inner's instructions 0, 1-2 and 3-end are on lines 10, 11 and 12 of
    /Engine/Source/T.cpp."""
    m = parse_module(debug)
    body = m.bodies[1]
    first = instruction_offsets(m.data, body.body, body.end)
    a0, a1, a2, end = (x - m.code_offset for x in (first[0], first[1], first[3], body.end))
    abbrev = bytes([1, 0x11, 1, 0x10, 0x17, 0x1B, 0x08, 0, 0, 2, 0x2E, 0, 0x11, 0x01, 0x12, 0x06, 0x03, 0x08, 0, 0, 0])
    die = b"\x01" + (0).to_bytes(4, "little") + b"/Engine/Source\0"
    die += b"\x02" + (body.body - m.code_offset).to_bytes(4, "little") + (body.end - body.body).to_bytes(4, "little")
    die += b"Inner\0\0"
    unit = (4).to_bytes(2, "little") + (0).to_bytes(4, "little") + b"\x04" + die
    info = len(unit).to_bytes(4, "little") + unit
    header = bytes([1, 1, 1, 0xFB, 14, 13, 0, 1, 1, 1, 1, 0, 0, 0, 1, 0, 0, 1]) + b"\0" + b"T.cpp\0\0\0\0" + b"\0"
    program = b"\x00\x05\x02" + a0.to_bytes(4, "little") + b"\x03" + w.sleb(9) + b"\x01"
    program += b"\x02" + w.uleb(a1 - a0) + b"\x03\x01\x01" + b"\x02" + w.uleb(a2 - a1) + b"\x03\x01\x01"
    program += b"\x02" + w.uleb(end - a2) + b"\x00\x01\x01"
    lines = (4).to_bytes(2, "little") + len(header).to_bytes(4, "little") + header + program
    return (
        w.custom(".debug_abbrev", abbrev)
        + w.custom(".debug_info", info)
        + w.custom(".debug_line", len(lines).to_bytes(4, "little") + lines)
    )


def debug_module() -> bytes:
    plain = tiny(INNER_DEBUG, NAMES)
    return plain + dwarf_for(plain)


def breakpad_problems(text: str) -> list[str]:
    """What breaks the Breakpad format: MODULE first, FILE records before any FUNC, each line record inside its FUNC,
    after the one before it, naming a FILE."""
    lines = text.rstrip("\n").split("\n")
    problems = [] if lines[0].startswith("MODULE Wasm ") else ["MODULE is not first"]
    files: set[int] = set()
    func, covered = (0, 0), 0
    for n, line in enumerate(lines[1:], 2):
        parts = line.split(" ")
        if parts[0] == "FILE":
            files.add(int(parts[1]))
        elif parts[0] == "FUNC":
            func = (int(parts[1], 16), int(parts[2], 16))
            covered = func[0]
        else:
            start, size, _, file = int(parts[0], 16), int(parts[1], 16), int(parts[2]), int(parts[3])
            if file not in files or size <= 0 or start < covered or start + size > func[0] + func[1]:
                problems.append(f"line {n}: {line}")
            covered = start + size
    return problems


def line_at(text: str, offset: int) -> tuple[str, int] | None:
    """(function name, line) for a shipped offset, as a Breakpad reader finds it."""
    name, found = "", None
    for line in text.split("\n"):
        parts = line.split(" ")
        if parts[0] == "FUNC":
            name = " ".join(parts[4:])
        elif len(parts) == 4 and parts[0] not in ("FILE", "MODULE"):
            start, size = int(parts[0], 16), int(parts[1], 16)
            if start <= offset < start + size:
                found = (name, int(parts[2]))
    return found


def write(tmp_path: Path, name: str, data: bytes) -> Path:
    path = tmp_path / name
    path.write_bytes(data)
    return path


def test_instruction_offsets_skip_each_immediate() -> None:
    code = b"\x41\xff\x00" + b"\x28\x02\x10" + b"\x0e\x02\x00\x01\x02" + b"\xfc\x0a\x00\x00" + b"\x44" + bytes(8)
    data = w.body([], code + b"\x0b")
    assert instruction_offsets(data, 1, len(data)) == [2, 5, 8, 13, 17, 26]


def test_identical_functions_just_shift() -> None:
    debug, shipped = parse_module(tiny(INNER_SHIPPED, NAMES)), parse_module(tiny(INNER_SHIPPED))
    code_map = CodeMap(debug, shipped)
    assert code_map.to_shipped(debug.bodies[1].body + 3, 1) == shipped.bodies[1].body + 3


def test_reordered_locals_map_instruction_to_instruction() -> None:
    debug, shipped = parse_module(tiny(INNER_DEBUG)), parse_module(tiny(INNER_SHIPPED))
    there = instruction_offsets(debug.data, debug.bodies[1].body, debug.bodies[1].end)
    here = instruction_offsets(shipped.data, shipped.bodies[1].body, shipped.bodies[1].end)
    code_map = CodeMap(debug, shipped)
    assert [code_map.to_shipped(x, 1) for x in there] == here
    assert code_map.to_shipped(debug.bodies[1].body, 1) == shipped.bodies[1].body
    assert code_map.end_to_shipped(debug.bodies[1].end, 1) == shipped.bodies[1].end


@pytest.mark.parametrize(
    "shipped",
    [
        tiny(INNER_SHIPPED.replace(b"\x41\x80\x01", b"\x41\x81\x01")),
        tiny(INNER_SHIPPED.replace(b"\x20\x02\x1a", b"\x20\x01\x1a")),
        w.module(w.types(([], [])), w.imports(("m", "f", 0)), w.functions(0), w.code(OUTER)),
    ],
    ids=["other constant", "two debug locals onto one", "other function count"],
)
def test_a_debug_wasm_from_another_link_stops_the_tool(shipped: bytes) -> None:
    with pytest.raises(NotSameLink):
        CodeMap(parse_module(tiny(INNER_DEBUG)), parse_module(shipped))


def test_without_dwarf_every_function_gets_a_line_0_record(tmp_path: Path) -> None:
    data = tiny(INNER_SHIPPED, NAMES)
    text, _ = build_psym(write(tmp_path, "Game.wasm", data), None, None)
    module_id = hashlib.sha256(data).hexdigest()[:32].upper() + "0"
    assert text.startswith(f"MODULE Wasm wasm32 {module_id} Game.wasm\nFILE 0 Game.wasm\nFILE 1 Game.wasm\n")
    assert breakpad_problems(text) == []
    funcs = [line.split(" ") for line in text.split("\n") if line.startswith("FUNC ")]
    shipped = parse_module(data)
    assert [f[4] for f in funcs] == ["Outer", "Inner(int)"]
    # FUNCs are contiguous: each reaches the next body, the last ends at its own end.
    assert int(funcs[0][1], 16) + int(funcs[0][2], 16) == shipped.bodies[1].body
    assert int(funcs[1][1], 16) + int(funcs[1][2], 16) == shipped.bodies[1].end
    assert f"{shipped.bodies[1].end - 4:x} 4 0 1" in text.split("\n")  # the closing record


def test_dwarf_lines_land_on_the_shipped_instructions(tmp_path: Path) -> None:
    shipped_bytes = tiny(INNER_SHIPPED)
    shipped = parse_module(shipped_bytes)
    text, summary = build_psym(
        write(tmp_path, "Game.wasm", shipped_bytes), None, write(tmp_path, "Game.debug.wasm", debug_module())
    )
    assert breakpad_problems(text) == []
    assert "FILE 0 /Engine/Source/T.cpp" in text
    here = instruction_offsets(shipped.data, shipped.bodies[1].body, shipped.bodies[1].end)
    assert [line_at(text, here[k]) for k in (0, 1, 2, 3)] == [
        ("Inner(int)", 10),
        ("Inner(int)", 11),
        ("Inner(int)", 11),
        ("Inner(int)", 12),
    ]
    assert line_at(text, shipped.bodies[0].body) == ("Outer", 0)
    assert summary.startswith("2 functions, 1 files")


def test_the_symbol_map_names_what_the_name_section_leaves_out() -> None:
    shipped = parse_module(tiny(INNER_SHIPPED, w.names({2: "Inner(int)"})))
    assert merge_names(None, shipped, {0: "m.f", 1: "Outer()", 2: "ignored"}) == {
        0: "m.f",
        1: "Outer()",
        2: "Inner(int)",
    }


def test_a_symbol_map_from_another_link_is_refused() -> None:
    with pytest.raises(StaleSymbolMap):
        merge_names(None, parse_module(tiny(INNER_SHIPPED)), {0: "a", 1: "b", 2: "c", 3: "d"})


def test_names_stay_as_they_are_without_cxxfilt() -> None:
    assert demangle({1: "_Z3foov"}, None) == {1: "_Z3foov"}


RECORD_CASES: list[tuple[str, list[LineRecord], list[LineRecord]]] = [
    ("no lines", [], [LineRecord(100, 20, 0, 9)]),
    (
        "start before the first line",
        [LineRecord(105, 5, 7, 1)],
        [LineRecord(100, 5, 0, 9), LineRecord(105, 5, 7, 1)],
    ),
    (
        "overlap: the first wins",
        [LineRecord(100, 10, 7, 1), LineRecord(105, 10, 8, 1)],
        [LineRecord(100, 10, 7, 1), LineRecord(110, 5, 8, 1)],
    ),
    (
        "a copy inside an earlier record is dropped",
        [LineRecord(100, 10, 7, 1), LineRecord(102, 3, 9, 1)],
        [LineRecord(100, 10, 7, 1)],
    ),
    ("clipped at the limit", [LineRecord(100, 30, 7, 1)], [LineRecord(100, 20, 7, 1)]),
]


@pytest.mark.parametrize(("records", "kept"), [c[1:] for c in RECORD_CASES], ids=[c[0] for c in RECORD_CASES])
def test_line_records_of_a_function_from_100_to_120(records: list[LineRecord], kept: list[LineRecord]) -> None:
    assert line_records(records, 100, 120, no_line_file=9) == kept


def run_symbols(*args: str) -> subprocess.CompletedProcess[str]:
    tools = Path(uewasm.__file__).resolve().parents[1]
    command = [sys.executable, "-m", "uewasm", "symbols", *args]
    return subprocess.run(command, cwd=tools, capture_output=True, text=True, check=False)


def test_the_command_line_ubt_runs(tmp_path: Path) -> None:
    wasm = write(tmp_path, "Game.wasm", tiny(INNER_SHIPPED))
    (tmp_path / "Game.js.symbols").write_text("0:m.f\n1:Outer()\n2:Inner(int)\n")
    debug = write(tmp_path, "Game.wasm.debug.wasm", debug_module())
    out = tmp_path / "Game.wasm.psym"
    args = ["--wasm", str(wasm), "--symbols", str(tmp_path / "Game.js.symbols"), "--debug-wasm", str(debug)]
    result = run_symbols(*args, "-o", str(out))
    assert result.returncode == 0, result.stderr
    assert "FUNC" in out.read_text()


def test_a_bad_module_fails_the_build(tmp_path: Path) -> None:
    result = run_symbols("--wasm", str(write(tmp_path, "Game.wasm", b"not wasm")))
    assert result.returncode == 1
    assert "symbols: error" in result.stderr
