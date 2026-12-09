"""Source lines per shipped function: the debug .wasm's DWARF line rows, moved to shipped offsets.

Inlined code stays in its outer function with its own file and line, as Breakpad expects.
"""

from __future__ import annotations

from dataclasses import dataclass, field

from uewasm.lib.wasm_binary import Module
from uewasm.symbols.code_map import CodeMap
from uewasm.symbols.dwarf_forms import Strings
from uewasm.symbols.dwarf_lines import LineProgram, Sequence, program_offsets, read_program
from uewasm.symbols.dwarf_units import CompileUnit, DebugInfo

TOMBSTONES = frozenset({0xFFFFFFFF, 0xFFFFFFFE, 0xFFFFFFFFFFFFFFFF, 0xFFFFFFFFFFFFFFFE})  # addresses of dropped code
DEFAULT_ADDRESS_SIZE = 4


@dataclass(frozen=True)
class LineRecord:
    start: int  # file offset in the shipped .wasm
    size: int
    line: int  # 0 is Breakpad's "no line"
    file: int  # number in `Lines.files`


@dataclass
class Lines:
    files: dict[str, int] = field(default_factory=dict[str, int])  # path -> FILE number, in first-seen order
    by_function: dict[int, list[LineRecord]] = field(default_factory=dict[int, list[LineRecord]])


@dataclass(frozen=True)
class _Kept:
    """One sequence's rows inside one function, in debug-file offsets, and how well it covers the function."""

    rows: list[tuple[int, int, int, int]]  # (start, stop, line, file number)
    score: tuple[bool, bool, int]  # starts at the body, ends at its end, bytes covered


def read_lines(debug: Module, shipped: Module) -> Lines:
    if not debug.custom_section(".debug_line"):
        raise ValueError("the debug .wasm has no DWARF line table (.debug_line)")
    code_map = CodeMap(debug, shipped)
    strings = Strings(
        debug.custom_section(".debug_str"),
        debug.custom_section(".debug_line_str"),
        debug.custom_section(".debug_str_offsets"),
    )
    info = DebugInfo(debug.custom_section(".debug_info"), debug.custom_section(".debug_abbrev"), strings)
    section = debug.custom_section(".debug_line")
    programs = program_offsets(section)
    all_units = info.compile_units()
    units, fallback = pair_units(all_units, programs), common_folder(all_units)
    lines, best = Lines(), dict[int, _Kept]()
    for offset in programs:
        unit = units.get(offset)
        folder, address_size = (unit.comp_dir, unit.address_size) if unit else (fallback, DEFAULT_ADDRESS_SIZE)
        try:
            program = read_program(section, offset, folder, address_size, strings)
        except (ValueError, IndexError):
            continue  # one unreadable program loses its own lines only
        _keep_best(debug, program, lines, best)
    for func, kept in best.items():
        lines.by_function[func] = _to_shipped(code_map, func, kept.rows)
    return lines


def pair_units(units: list[CompileUnit], programs: list[int]) -> dict[int, CompileUnit]:
    """Each line program's compile unit. Binaryen can rewrite .debug_line without updating the units' offsets into
    it; then, if the counts agree and the old offsets still increase, units and programs pair up in order."""
    stmts = [u.stmt_list for u in units if u.stmt_list is not None]
    stale = any(s not in programs for s in stmts)
    if stale and len(units) == len(programs) and stmts == sorted(set(stmts)):
        return dict(zip(programs, units, strict=True))
    return {u.stmt_list: u for u in units if u.stmt_list is not None}


def common_folder(units: list[CompileUnit]) -> str:
    """The one folder every readable unit was compiled in (a UBT build compiles in Engine/Source), else ""."""
    folders = {u.comp_dir for u in units if u.readable}
    return folders.pop() if len(folders) == 1 else ""


def _keep_best(debug: Module, program: LineProgram, lines: Lines, best: dict[int, _Kept]) -> None:
    """Adds a program's sequences, keeping per function the sequence that covers it best: copies of inline or
    template functions the link dropped can leave their rows on the copy it kept."""
    numbers = [lines.files.setdefault(path, len(lines.files)) if path else None for path in program.paths]
    for sequence in program.sequences:
        if not sequence.rows or sequence.rows[0].address in TOMBSTONES:
            continue
        for func, kept in _split_by_function(debug, sequence, numbers).items():
            if func not in best or kept.score > best[func].score:
                best[func] = kept


def _split_by_function(debug: Module, sequence: Sequence, numbers: list[int | None]) -> dict[int, _Kept]:
    base, rows = debug.code_offset, sequence.rows
    per: dict[int, list[tuple[int, int, int, int]]] = {}
    for k, row in enumerate(rows):
        start = row.address + base
        stop = (rows[k + 1].address if k + 1 < len(rows) else sequence.end) + base
        func = debug.function_at(start)
        number = numbers[row.file] if row.file < len(numbers) else None
        if func is None or stop <= start or number is None:
            continue
        per.setdefault(func, []).append((start, min(stop, debug.bodies[func].end), row.line, number))
    kept: dict[int, _Kept] = {}
    for func, func_rows in per.items():
        body = debug.bodies[func]
        reaches_end = func_rows[-1][1] == body.end or sequence.end + base == body.end
        covered = sum(stop - start for start, stop, _, _ in func_rows)
        kept[func] = _Kept(func_rows, (func_rows[0][0] == body.body, reaches_end, covered))
    return kept


def _to_shipped(code_map: CodeMap, func: int, rows: list[tuple[int, int, int, int]]) -> list[LineRecord]:
    end = code_map.shipped.bodies[func].end
    records: list[LineRecord] = []
    for start, stop, line, number in rows:
        first = code_map.to_shipped(start, func)
        last = min(code_map.end_to_shipped(stop, func), end)
        if last > first:
            records.append(LineRecord(first, last - first, line, number))
    return records
