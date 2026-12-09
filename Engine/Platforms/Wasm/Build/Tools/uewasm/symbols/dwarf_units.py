"""The compile units of .debug_info, as far as line tables need them: where each unit's line program is, and the
folder its relative paths start from.

Binaryen's DWARF update can leave a unit's length stale, so a unit whose declared end is not a unit header is
followed by a search for the next compile unit header instead of giving up on the rest.
"""

from __future__ import annotations

import re
from dataclasses import dataclass

from uewasm.lib.wasm_binary import read_uleb
from uewasm.symbols.dwarf_forms import Encoding, Strings, number, read_form

TAG_COMPILE_UNIT = 0x11
AT_STMT_LIST = 0x10
AT_COMP_DIR = 0x1B
AT_STR_OFFSETS_BASE = 0x72
FORM_IMPLICIT_CONST = 0x21
DWARF64_MARK = 0xFFFFFFFF
TYPE_UNITS = (2, 6)  # DWARF 5 unit types with a signature and a type offset
SPLIT_UNITS = (4, 5)  # DWARF 5 unit types with a dwo id
# A DWARF 2-4 unit header: 4-byte length, version 2-5, a 4-byte abbreviation offset, address size 4 or 8.
_HEADER_SHAPE = re.compile(rb"(?s)(?=.{4}[\x02-\x05]\x00.{4}[\x04\x08])")


@dataclass(frozen=True)
class Abbrev:
    tag: int
    attributes: tuple[tuple[int, int], ...]  # (attribute, form)


@dataclass(frozen=True)
class UnitHeader:
    encoding: Encoding
    abbrev_offset: int
    first_die: int
    end: int  # declared end, clamped to the section


@dataclass(frozen=True)
class CompileUnit:
    address_size: int
    stmt_list: int | None  # offset of its line program in .debug_line
    comp_dir: str
    readable: bool = True


def read_abbrevs(data: bytes, pos: int) -> dict[int, Abbrev]:
    table: dict[int, Abbrev] = {}
    while True:
        code, pos = read_uleb(data, pos)
        if code == 0:
            return table
        tag, pos = read_uleb(data, pos)
        pos += 1  # has-children flag
        attributes: list[tuple[int, int]] = []
        while True:
            name, pos = read_uleb(data, pos)
            form, pos = read_uleb(data, pos)
            if form == FORM_IMPLICIT_CONST:
                pos = read_uleb(data, pos)[1]  # the constant itself (signed, same length rule)
            if name == 0 and form == 0:
                break
            attributes.append((name, form))
        table[code] = Abbrev(tag, tuple(attributes))


class DebugInfo:
    def __init__(self, info: bytes, abbrev: bytes, strings: Strings) -> None:
        self.info, self.abbrev, self.strings = info, abbrev, strings
        self._abbrevs: dict[int, dict[int, Abbrev]] = {}

    def abbrevs(self, offset: int) -> dict[int, Abbrev]:
        if offset not in self._abbrevs:
            self._abbrevs[offset] = read_abbrevs(self.abbrev, offset)
        return self._abbrevs[offset]

    def header(self, pos: int) -> UnitHeader | None:
        """The unit header at pos, or None if the bytes there are not one."""
        d = self.info
        if pos + 11 > len(d):
            return None
        length, offset_size, at = number(d, pos, 4), 4, pos + 4
        if length == DWARF64_MARK:
            length, offset_size, at = number(d, pos + 4, 8), 8, pos + 12
        version = number(d, at, 2)
        if not 2 <= version <= 5 or length < 7:
            return None
        end, at = min(at + length, len(d)), at + 2
        if version >= 5:
            unit_type, address_size = d[at], d[at + 1]
            abbrev_offset, at = number(d, at + 2, offset_size), at + 2 + offset_size
            at += 8 + offset_size if unit_type in TYPE_UNITS else 8 if unit_type in SPLIT_UNITS else 0
        else:
            abbrev_offset, address_size = number(d, at, offset_size), d[at + offset_size]
            at += offset_size + 1
        if abbrev_offset >= len(self.abbrev) or address_size not in (4, 8):
            return None
        return UnitHeader(Encoding(version, address_size, offset_size), abbrev_offset, at, end)

    def compile_units(self) -> list[CompileUnit]:
        units: list[CompileUnit] = []
        pos: int | None = 0
        while pos is not None and pos < len(self.info):
            header = self.header(pos)
            if header is None:
                pos = self._next_compile_unit(pos + 1)
                continue
            units.append(self._read_unit(header))
            if header.end < len(self.info) and self.header(header.end) is None:
                pos = self._next_compile_unit(pos + 1)
            else:
                pos = header.end
        return units

    def _next_compile_unit(self, start: int) -> int | None:
        """The next DWARF 2-4 header at or after start whose first entry is a compile unit."""
        for match in _HEADER_SHAPE.finditer(self.info, start):
            header = self.header(match.start())
            if header is not None and header.encoding.version < 5 and self._first_tag(header) == TAG_COMPILE_UNIT:
                return match.start()
        return None

    def _first_tag(self, header: UnitHeader) -> int | None:
        try:
            code = read_uleb(self.info, header.first_die)[0]
            abbrev = self.abbrevs(header.abbrev_offset).get(code)
        except (ValueError, IndexError):
            return None
        return abbrev.tag if abbrev else None

    def _read_unit(self, header: UnitHeader) -> CompileUnit:
        """The unit's first entry, which is the compile unit; its attributes name the line program and folder."""
        enc = header.encoding
        try:
            code, pos = read_uleb(self.info, header.first_die)
            values: dict[int, object] = {}
            for name, form in self.abbrevs(header.abbrev_offset)[code].attributes:
                value, pos = read_form(self.info, pos, form, enc, self.strings)
                values[name] = value
                if name == AT_STR_OFFSETS_BASE and isinstance(value, int):
                    enc = Encoding(enc.version, enc.address_size, enc.offset_size, value)
        except (ValueError, IndexError, KeyError):
            return CompileUnit(enc.address_size, None, "", readable=False)
        stmt_list, comp_dir = values.get(AT_STMT_LIST), values.get(AT_COMP_DIR)
        return CompileUnit(
            enc.address_size,
            stmt_list if isinstance(stmt_list, int) else None,
            comp_dir if isinstance(comp_dir, str) else "",
        )
