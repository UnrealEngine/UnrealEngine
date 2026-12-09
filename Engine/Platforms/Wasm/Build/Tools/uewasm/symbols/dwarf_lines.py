"""DWARF line programs (.debug_line, versions 2 to 5): each program's file paths and its address-to-line rows."""

from __future__ import annotations

from collections.abc import Callable
from dataclasses import dataclass, field

from uewasm.lib.wasm_binary import read_sleb, read_uleb, skip_leb
from uewasm.symbols.dwarf_forms import Encoding, Strings, c_string, number, read_form

DWARF64_MARK = 0xFFFFFFFF
CONTENT_PATH, CONTENT_DIRECTORY = 1, 2  # DWARF 5 entry content types


@dataclass(frozen=True)
class LineRow:
    address: int  # from the start of the Code section's contents
    file: int
    line: int


@dataclass(frozen=True)
class Sequence:
    rows: list[LineRow]
    end: int  # address after the last row's code


@dataclass(frozen=True)
class LineProgram:
    paths: list[str]  # by file number; "" for a number that names no file
    sequences: list[Sequence]


def program_offsets(section: bytes) -> list[int]:
    """Where each line program starts, walking the programs by their own lengths."""
    offsets: list[int] = []
    pos = 0
    while pos + 4 <= len(section):
        length, size = number(section, pos, 4), 4
        if length == DWARF64_MARK:
            length, size = number(section, pos + 4, 8), 12
        if length == 0 or pos + size + length > len(section):
            break
        offsets.append(pos)
        pos += size + length
    return offsets


@dataclass
class _Header:
    min_inst: int = 1
    line_base: int = 0
    line_range: int = 1
    opcode_base: int = 1
    standard_lengths: bytes = b""
    program: int = 0
    end: int = 0
    paths: list[str] = field(default_factory=list[str])
    folders: list[str] = field(default_factory=list[str])
    comp_dir: str = ""

    def path_of(self, name: str, folder_index: int) -> str:
        folder = self.folders[folder_index] if folder_index < len(self.folders) else ""
        return file_path(name, folder, self.comp_dir)


def read_program(section: bytes, offset: int, comp_dir: str, address_size: int, strings: Strings) -> LineProgram:
    header = _read_header(section, offset, comp_dir, address_size, strings)
    machine = _Machine(header)
    pos = header.program
    while pos < header.end:
        pos = machine.step(section, pos)
    return LineProgram(header.paths, machine.sequences)


def _read_header(d: bytes, pos: int, comp_dir: str, address_size: int, strings: Strings) -> _Header:
    length, offset_size, pos = number(d, pos, 4), 4, pos + 4
    if length == DWARF64_MARK:
        length, offset_size, pos = number(d, pos, 8), 8, pos + 8
    end, version = pos + length, number(d, pos, 2)
    pos += 2 + (2 if version >= 5 else 0)  # DWARF 5: address and segment selector sizes
    header_length, pos = number(d, pos, offset_size), pos + offset_size
    h = _Header(end=end, program=pos + header_length, min_inst=d[pos], comp_dir=comp_dir)
    pos += 2 if version >= 4 else 1  # (maximum operations per instruction from DWARF 4)
    pos += 1  # default_is_stmt
    h.line_base = d[pos] - 256 if d[pos] > 127 else d[pos]
    h.line_range, h.opcode_base = d[pos + 1], d[pos + 2]
    h.standard_lengths = d[pos + 3 : pos + 2 + h.opcode_base]
    pos += 2 + h.opcode_base
    if version >= 5:
        enc = Encoding(version, address_size, offset_size)
        dirs, pos = _entries(d, pos, enc, strings)
        files, _ = _entries(d, pos, enc, strings)
        h.folders = [str(e.get(CONTENT_PATH) or "") for e in dirs]
        named = [(str(e.get(CONTENT_PATH) or ""), _int(e.get(CONTENT_DIRECTORY))) for e in files]
    else:
        h.folders, named = _v4_tables(d, pos, comp_dir)
    h.paths = [h.path_of(name, i) for name, i in named]
    return h


def _int(value: object) -> int:
    return value if isinstance(value, int) else 0


def _entries(d: bytes, pos: int, enc: Encoding, strings: Strings) -> tuple[list[dict[int, object]], int]:
    """A DWARF 5 directory or file table: entry formats, then entries."""
    format_count, pos = d[pos], pos + 1
    formats: list[tuple[int, int]] = []
    for _ in range(format_count):
        content, pos = read_uleb(d, pos)
        form, pos = read_uleb(d, pos)
        formats.append((content, form))
    count, pos = read_uleb(d, pos)
    entries: list[dict[int, object]] = []
    for _ in range(count):
        entry: dict[int, object] = {}
        for content, form in formats:
            entry[content], pos = read_form(d, pos, form, enc, strings)
        entries.append(entry)
    return entries, pos


def _v4_tables(d: bytes, pos: int, comp_dir: str) -> tuple[list[str], list[tuple[str, int]]]:
    """DWARF 2-4: include directories (index 0 is the unit's folder), then files; file 0 names nothing."""
    folders = [comp_dir]
    while d[pos]:
        folder, pos = c_string(d, pos)
        folders.append(folder)
    pos += 1
    files: list[tuple[str, int]] = [("", 0)]
    while d[pos]:
        name, pos = c_string(d, pos)
        folder_index, pos = read_uleb(d, pos)
        pos = skip_leb(d, skip_leb(d, pos))  # modification time, length
        files.append((name, folder_index))
    return folders, files


def file_path(name: str, folder: str, comp_dir: str) -> str:
    """A file's path, with its folder and the unit's folder put in front when relative."""
    if not name:
        return ""
    if folder and not is_absolute(folder) and comp_dir and folder != comp_dir:
        folder = comp_dir.rstrip("/\\") + "/" + folder
    return clean_path(name if is_absolute(name) or not folder else folder.rstrip("/\\") + "/" + name)


def is_absolute(path: str) -> bool:
    return path.startswith(("/", "\\")) or (len(path) > 2 and path[1] == ":")


def clean_path(path: str) -> str:
    """Forward slashes, no "." parts, and ".." folded into the part before it."""
    parts: list[str] = []
    for part in path.replace("\\", "/").split("/"):
        if part == ".." and parts and parts[-1] not in ("", ".."):
            parts.pop()
        elif part != "." and (part or not parts):
            parts.append(part)
    return "/".join(parts)


# Standard opcodes.
COPY, ADVANCE_PC, ADVANCE_LINE, SET_FILE, SET_COLUMN = 1, 2, 3, 4, 5
CONST_ADD_PC, FIXED_ADVANCE_PC = 8, 9
NO_OPERAND = (6, 7, 10, 11)  # negate_stmt, basic_block, prologue_end, epilogue_begin
# Extended opcodes.
END_SEQUENCE, SET_ADDRESS, DEFINE_FILE = 1, 2, 3


class _Machine:
    """The DWARF line-number state machine; only address, file and line matter for Breakpad."""

    def __init__(self, header: _Header) -> None:
        self.h = header
        self.sequences: list[Sequence] = []
        self._rows: list[LineRow] = []
        self._reset()
        self._standard: dict[int, Callable[[bytes, int], int]] = {
            COPY: self._copy,
            ADVANCE_PC: self._advance_pc,
            ADVANCE_LINE: self._advance_line,
            SET_FILE: self._set_file,
            SET_COLUMN: skip_leb,
            CONST_ADD_PC: self._const_add_pc,
            FIXED_ADVANCE_PC: self._fixed_advance_pc,
            **{op: (lambda _, pos: pos) for op in NO_OPERAND},
        }

    def _reset(self) -> None:
        self.address, self.file, self.line = 0, 1, 1

    def _emit(self) -> None:
        self._rows.append(LineRow(self.address, self.file, self.line))

    def step(self, d: bytes, pos: int) -> int:
        op, pos = d[pos], pos + 1
        if op >= self.h.opcode_base:  # a special opcode: advance address and line, then emit a row
            adjusted = op - self.h.opcode_base
            self.address += (adjusted // self.h.line_range) * self.h.min_inst
            self.line += self.h.line_base + adjusted % self.h.line_range
            self._emit()
            return pos
        if op == 0:
            return self._extended(d, pos)
        if op in self._standard:
            return self._standard[op](d, pos)
        for _ in range(self.h.standard_lengths[op - 1]):  # an opcode this reader does not know: skip its operands
            pos = skip_leb(d, pos)
        return pos

    def _extended(self, d: bytes, pos: int) -> int:
        size, pos = read_uleb(d, pos)
        sub = d[pos]
        if sub == END_SEQUENCE:
            self.sequences.append(Sequence(self._rows, self.address))
            self._rows = []
            self._reset()
        elif sub == SET_ADDRESS:
            self.address = number(d, pos + 1, size - 1)
        elif sub == DEFINE_FILE:
            name, after = c_string(d, pos + 1)
            self.h.paths.append(self.h.path_of(name, read_uleb(d, after)[0]))
        return pos + size

    def _copy(self, _: bytes, pos: int) -> int:
        self._emit()
        return pos

    def _advance_pc(self, d: bytes, pos: int) -> int:
        delta, pos = read_uleb(d, pos)
        self.address += delta * self.h.min_inst
        return pos

    def _advance_line(self, d: bytes, pos: int) -> int:
        delta, pos = read_sleb(d, pos)
        self.line += delta
        return pos

    def _set_file(self, d: bytes, pos: int) -> int:
        self.file, pos = read_uleb(d, pos)
        return pos

    def _const_add_pc(self, _: bytes, pos: int) -> int:
        self.address += ((255 - self.h.opcode_base) // self.h.line_range) * self.h.min_inst
        return pos

    def _fixed_advance_pc(self, d: bytes, pos: int) -> int:
        self.address += number(d, pos, 2)
        return pos + 2
