"""The .psym text: Breakpad's symbol format, shaped for the crash backend's BreakpadSymbolEncoder.

    MODULE Wasm <wasm32|wasm64> <id> <Game>.wasm    id: first 16 bytes of the shipped .wasm's SHA-256 in hex, then 0
    FILE <n> <path>
    FUNC <addr> <size> 0 <name>                     addr: file offset of the body, after its size
    <addr> <size> <line> <file>                     line records, inside their FUNC, never overlapping

Addresses are byte offsets into the shipped .wasm, which is what a crash report's frames hold.
"""

from __future__ import annotations

import hashlib
from dataclasses import dataclass

from uewasm.lib.wasm_binary import FunctionBody
from uewasm.symbols.line_records import LineRecord, Lines

NO_LINE = 0  # Breakpad's "no line"
CLOSING_BYTES = 4  # the encoder ends its last record this many bytes after it starts


def module_id(wasm: bytes) -> str:
    return hashlib.sha256(wasm).hexdigest()[:32].upper() + "0"


@dataclass(frozen=True)
class PsymInput:
    module_name: str
    memory64: bool
    module_id: str
    imported_functions: int
    bodies: list[FunctionBody]
    names: dict[int, str]
    lines: Lines


def render_psym(psym: PsymInput) -> str:
    out = [f"MODULE Wasm {'wasm64' if psym.memory64 else 'wasm32'} {psym.module_id} {psym.module_name}"]
    out += [f"FILE {number} {path}" for path, number in sorted(psym.lines.files.items(), key=lambda item: item[1])]
    # The encoder finds a function only through its line records, so code without lines gets a line-0 record in a
    # FILE named after the module. The last function's closing record names one more FILE: the encoder skips a
    # record with the same line and file as the one before it.
    no_line_file = len(psym.lines.files)
    needs_no_line = any(_first_line(psym, i, body) > body.body for i, body in enumerate(psym.bodies))
    closing_file = no_line_file + 1 if needs_no_line else no_line_file
    if needs_no_line:
        out.append(f"FILE {no_line_file} {psym.module_name}")
    out.append(f"FILE {closing_file} {psym.module_name}")
    for i, body in enumerate(psym.bodies):
        out += _function(psym, i, body, no_line_file, closing_file)
    return "\n".join(out) + "\n"


def _first_line(psym: PsymInput, i: int, body: FunctionBody) -> int:
    records = psym.lines.by_function.get(i)
    return min(r.start for r in records) if records else body.end


def _function(psym: PsymInput, i: int, body: FunctionBody, no_line_file: int, closing_file: int) -> list[str]:
    index = i + psym.imported_functions
    name = psym.names.get(index) or f"wasm-function[{index}]"
    # A FUNC reaches the next body: the next function's size bytes hold no code, and a gap would make the encoder
    # add a dummy record and misplace its own last record.
    is_last = i == len(psym.bodies) - 1
    reach = body.end if is_last else psym.bodies[i + 1].body
    out = [f"FUNC {body.body:x} {reach - body.body:x} 0 {name}"]
    closing = is_last and body.end - body.body > CLOSING_BYTES
    limit = body.end - CLOSING_BYTES if closing else body.end
    out += [_record(r) for r in line_records(psym.lines.by_function.get(i, []), body.body, limit, no_line_file)]
    if closing:
        out.append(_record(LineRecord(body.end - CLOSING_BYTES, CLOSING_BYTES, NO_LINE, closing_file)))
    return out


def line_records(records: list[LineRecord], start: int, limit: int, no_line_file: int) -> list[LineRecord]:
    """A function's records from `start` up to `limit`, sorted, without overlaps (the first one wins), with a line-0
    record before the first line so the function's start is found too."""
    kept: list[LineRecord] = []
    covered = start
    ordered = sorted(records, key=lambda r: (r.start, r.size, r.line, r.file))
    if not ordered or ordered[0].start > start:
        covered = min(ordered[0].start, limit) if ordered else limit
        if covered > start:
            kept.append(LineRecord(start, covered - start, NO_LINE, no_line_file))
    for record in ordered:
        first = max(record.start, covered)
        last = min(record.start + record.size, limit)
        if last > first:
            kept.append(LineRecord(first, last - first, record.line, record.file))
            covered = last
    return kept


def _record(r: LineRecord) -> str:
    return f"{r.start:x} {r.size:x} {r.line} {r.file}"
