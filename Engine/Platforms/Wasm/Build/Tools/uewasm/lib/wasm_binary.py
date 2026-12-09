"""The WebAssembly binary format as the tools read it: LEB128 numbers, sections, and a module's functions and names.

This is the only parser of the format in the package; `symbols`, `stage` and the code hash all go through it.
"""

from __future__ import annotations

import bisect
import hashlib
from dataclasses import dataclass, field
from enum import IntEnum
from functools import cached_property

MAGIC = b"\0asm"
HEADER_BYTES = 8  # magic and version


class SectionId(IntEnum):
    CUSTOM = 0
    TYPE = 1
    IMPORT = 2
    FUNCTION = 3
    MEMORY = 5
    CODE = 10
    DATA = 11


# The code hash leaves out the data section (it holds the build time) and custom sections (names, DWARF), so two links
# of the same code hash the same.
CODE_HASH_SKIPS = frozenset({SectionId.CUSTOM, SectionId.DATA})

FUNC_TYPE_FORM = 0x60
REF_TYPE_PREFIXES = (0x63, 0x64)  # (ref null ht) and (ref ht): a heap type follows
MEMORY64_FLAG = 0x04
HAS_MAX_FLAG = 0x01
NAME_SUBSECTION_FUNCTIONS = 1


class WasmFormatError(ValueError):
    """The bytes are not a WebAssembly module this reader understands."""


def read_uleb(data: bytes, pos: int) -> tuple[int, int]:
    """An unsigned LEB128 number at pos: (value, position after it)."""
    value = shift = 0
    while True:
        if pos >= len(data):
            raise WasmFormatError(f"LEB128 number runs past the end at byte {pos}")
        byte = data[pos]
        pos += 1
        value |= (byte & 0x7F) << shift
        shift += 7
        if byte < 0x80:
            return value, pos


def read_sleb(data: bytes, pos: int) -> tuple[int, int]:
    """A signed LEB128 number at pos: (value, position after it)."""
    value = shift = 0
    while True:
        if pos >= len(data):
            raise WasmFormatError(f"LEB128 number runs past the end at byte {pos}")
        byte = data[pos]
        pos += 1
        value |= (byte & 0x7F) << shift
        shift += 7
        if byte < 0x80:
            return (value - (1 << shift) if byte & 0x40 else value), pos


def skip_leb(data: bytes, pos: int) -> int:
    return read_uleb(data, pos)[1]


def skip_value_type(data: bytes, pos: int) -> int:
    """A value type is one byte, except a reference type with a heap type after it."""
    return skip_leb(data, pos + 1) if data[pos] in REF_TYPE_PREFIXES else pos + 1


@dataclass(frozen=True)
class Section:
    id: int
    body: int  # offset of the section's contents
    end: int


def sections(data: bytes) -> list[Section]:
    """Every section in file order. A size past the end of the file is an error, not a short section."""
    if data[:4] != MAGIC:
        raise WasmFormatError("not a WebAssembly module (no \\0asm header)")
    found: list[Section] = []
    pos = HEADER_BYTES
    while pos < len(data):
        size, body = read_uleb(data, pos + 1)
        if body + size > len(data):
            raise WasmFormatError(f"section {data[pos]} at byte {pos} runs past the end of the file")
        found.append(Section(data[pos], body, body + size))
        pos = body + size
    return found


def code_hash(data: bytes) -> str:
    """SHA-256 over each section's id and contents, skipping CODE_HASH_SKIPS."""
    digest = hashlib.sha256()
    for section in sections(data):
        if section.id not in CODE_HASH_SKIPS:
            digest.update(bytes([section.id]))
            digest.update(data[section.body : section.end])
    return digest.hexdigest()


@dataclass(frozen=True)
class FunctionBody:
    body: int  # first byte after the body's size: where its local declarations start
    end: int


@dataclass
class Module:
    data: bytes
    imported_functions: int = 0
    memory64: bool = False
    bodies: list[FunctionBody] = field(default_factory=list[FunctionBody])
    code_offset: int = -1  # start of the Code section's contents, where DWARF addresses count from
    custom: dict[str, tuple[int, int]] = field(default_factory=dict[str, tuple[int, int]])
    # Parameter count per defined function; None when the type section uses types this reader skips.
    param_counts: list[int] | None = None

    def custom_section(self, name: str) -> bytes:
        span = self.custom.get(name)
        return self.data[span[0] : span[1]] if span else b""

    @cached_property
    def body_starts(self) -> list[int]:
        return [b.body for b in self.bodies]

    def function_at(self, offset: int) -> int | None:
        """The defined function (0-based in the Code section) whose body holds a file offset."""
        i = bisect.bisect_right(self.body_starts, offset) - 1
        return i if i >= 0 and offset < self.bodies[i].end else None


def parse_module(data: bytes) -> Module:
    module = Module(data)
    type_params: list[int] | None = None
    function_types: list[int] = []
    for section in sections(data):
        if section.id == SectionId.CUSTOM:
            length, name_at = read_uleb(data, section.body)
            name = data[name_at : name_at + length].decode("utf-8", "replace")
            module.custom[name] = (name_at + length, section.end)
        elif section.id == SectionId.TYPE:
            type_params = _type_param_counts(data, section.body)
        elif section.id == SectionId.IMPORT:
            module.imported_functions, imported_memory64 = _read_imports(data, section.body)
            module.memory64 |= imported_memory64
        elif section.id == SectionId.FUNCTION:
            function_types = _read_uleb_vector(data, section.body)
        elif section.id == SectionId.MEMORY:
            count, pos = read_uleb(data, section.body)
            module.memory64 |= count > 0 and bool(data[pos] & MEMORY64_FLAG)
        elif section.id == SectionId.CODE:
            module.code_offset = section.body
            module.bodies = _read_bodies(data, section.body)
    if module.code_offset < 0:
        raise WasmFormatError("the module has no Code section")
    if type_params is not None and all(t < len(type_params) for t in function_types):
        module.param_counts = [type_params[t] for t in function_types]
    return module


def function_names(module: Module) -> dict[int, str]:
    """The name section's function names, by function index (imports first)."""
    data, names = module.data, dict[int, str]()
    span = module.custom.get("name")
    if span is None:
        return names
    pos, end = span
    while pos < end:
        subsection = data[pos]
        size, pos = read_uleb(data, pos + 1)
        if subsection == NAME_SUBSECTION_FUNCTIONS:
            count, at = read_uleb(data, pos)
            for _ in range(count):
                index, at = read_uleb(data, at)
                length, at = read_uleb(data, at)
                names[index] = data[at : at + length].decode("utf-8", "replace")
                at += length
        pos += size
    return names


def _read_uleb_vector(data: bytes, pos: int) -> list[int]:
    count, pos = read_uleb(data, pos)
    values: list[int] = []
    for _ in range(count):
        value, pos = read_uleb(data, pos)
        values.append(value)
    return values


def _read_bodies(data: bytes, pos: int) -> list[FunctionBody]:
    count, pos = read_uleb(data, pos)
    bodies: list[FunctionBody] = []
    for _ in range(count):
        size, body = read_uleb(data, pos)
        bodies.append(FunctionBody(body, body + size))
        pos = body + size
    return bodies


def _type_param_counts(data: bytes, pos: int) -> list[int] | None:
    """Parameter count per type, or None if a type is not a plain function type (GC types are not read)."""
    count, pos = read_uleb(data, pos)
    counts: list[int] = []
    for _ in range(count):
        if data[pos] != FUNC_TYPE_FORM:
            return None
        params, pos = read_uleb(data, pos + 1)
        for _ in range(params):
            pos = skip_value_type(data, pos)
        results, pos = read_uleb(data, pos)
        for _ in range(results):
            pos = skip_value_type(data, pos)
        counts.append(params)
    return counts


def _skip_limits(data: bytes, pos: int) -> tuple[int, int]:
    """Memory or table limits: (flags, position after them)."""
    flags, pos = read_uleb(data, pos)
    pos = skip_leb(data, pos)
    return flags, (skip_leb(data, pos) if flags & HAS_MAX_FLAG else pos)


class ImportKind(IntEnum):
    FUNCTION = 0
    TABLE = 1
    MEMORY = 2
    GLOBAL = 3
    TAG = 4


def _read_imports(data: bytes, pos: int) -> tuple[int, bool]:
    """(imported function count, whether an imported memory is 64-bit)."""
    count, pos = read_uleb(data, pos)
    functions, memory64 = 0, False
    for _ in range(count):
        for _ in range(2):  # module name, field name
            length, pos = read_uleb(data, pos)
            pos += length
        kind, pos = data[pos], pos + 1
        if kind == ImportKind.FUNCTION:
            functions += 1
            pos = skip_leb(data, pos)
        elif kind == ImportKind.TABLE:
            _, pos = _skip_limits(data, skip_value_type(data, pos))
        elif kind == ImportKind.MEMORY:
            flags, pos = _skip_limits(data, pos)
            memory64 |= bool(flags & MEMORY64_FLAG)
        elif kind == ImportKind.GLOBAL:
            pos = skip_value_type(data, pos) + 1  # value type, mutability
        elif kind == ImportKind.TAG:
            pos = skip_leb(data, pos + 1)  # attribute, type index
        else:
            raise WasmFormatError(f"unknown import kind {kind}")
    return functions, memory64
