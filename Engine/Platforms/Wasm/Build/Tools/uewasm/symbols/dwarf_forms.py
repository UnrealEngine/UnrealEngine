"""DWARF attribute forms (versions 2 to 5): how many bytes each takes, and the value of the ones the tool reads."""

from __future__ import annotations

from collections.abc import Callable
from dataclasses import dataclass
from enum import IntEnum

from uewasm.lib.wasm_binary import read_sleb, read_uleb

FormValue = int | str | None


class Form(IntEnum):
    ADDR = 0x01
    BLOCK2 = 0x03
    BLOCK4 = 0x04
    STRING = 0x08
    BLOCK = 0x09
    BLOCK1 = 0x0A
    SDATA = 0x0D
    STRP = 0x0E
    UDATA = 0x0F
    REF_ADDR = 0x10
    REF_UDATA = 0x15
    INDIRECT = 0x16
    SEC_OFFSET = 0x17
    EXPRLOC = 0x18
    STRX = 0x1A
    ADDRX = 0x1B
    STRP_SUP = 0x1D
    LINE_STRP = 0x1F
    IMPLICIT_CONST = 0x21
    LOCLISTX = 0x22
    RNGLISTX = 0x23
    STRX1 = 0x25
    STRX2 = 0x26
    STRX3 = 0x27
    STRX4 = 0x28


# Forms whose value is a fixed number of little-endian bytes.
FIXED_SIZES = {
    0x05: 2, 0x06: 4, 0x07: 8, 0x0B: 1, 0x0C: 1, 0x11: 1, 0x12: 2, 0x13: 4, 0x14: 8, 0x19: 0, 0x1C: 4, 0x1E: 16,
    0x20: 8, 0x29: 1, 0x2A: 2, 0x2B: 3, 0x2C: 4,
}  # fmt: skip
ULEB_FORMS = frozenset({Form.UDATA, Form.REF_UDATA, Form.ADDRX, Form.LOCLISTX, Form.RNGLISTX})
OFFSET_FORMS = frozenset({Form.SEC_OFFSET, Form.STRP_SUP})
STRX_SIZES = {Form.STRX1: 1, Form.STRX2: 2, Form.STRX3: 3, Form.STRX4: 4}
BLOCK_WIDTHS = {Form.BLOCK1: 1, Form.BLOCK2: 2, Form.BLOCK4: 4}


@dataclass(frozen=True)
class Strings:
    """The string sections forms point into."""

    str: bytes = b""
    line_str: bytes = b""
    str_offsets: bytes = b""


@dataclass(frozen=True)
class Encoding:
    """What a unit's header says about its values' sizes."""

    version: int
    address_size: int
    offset_size: int  # 4 for 32-bit DWARF, 8 for 64-bit
    str_offsets_base: int = 8  # where DWARF 5 string offsets start, unless the unit says otherwise


def c_string(data: bytes, pos: int) -> tuple[str, int]:
    end = data.index(b"\0", pos)
    return data[pos:end].decode("utf-8", "replace"), end + 1


def number(data: bytes, pos: int, size: int) -> int:
    return int.from_bytes(data[pos : pos + size], "little")


def read_form(data: bytes, pos: int, form: int, enc: Encoding, strings: Strings) -> tuple[FormValue, int]:
    """(value, position after it) of one attribute: strings decoded, numbers as ints, blocks as None."""
    if form == Form.INDIRECT:  # the real form comes first
        form, pos = read_uleb(data, pos)
    reader = next((read for matches, read in FORM_READERS if matches(form, enc)), _skip_block)
    return reader(data, pos, form, enc, strings)


def _fixed(data: bytes, pos: int, form: int, _: Encoding, __: Strings) -> tuple[FormValue, int]:
    return number(data, pos, FIXED_SIZES[form]), pos + FIXED_SIZES[form]


def _uleb(data: bytes, pos: int, _: int, __: Encoding, ___: Strings) -> tuple[FormValue, int]:
    return read_uleb(data, pos)


def _sleb(data: bytes, pos: int, _: int, __: Encoding, ___: Strings) -> tuple[FormValue, int]:
    return read_sleb(data, pos)


def _offset(data: bytes, pos: int, _: int, enc: Encoding, __: Strings) -> tuple[FormValue, int]:
    return number(data, pos, enc.offset_size), pos + enc.offset_size


def _address(data: bytes, pos: int, _: int, enc: Encoding, __: Strings) -> tuple[FormValue, int]:
    return number(data, pos, enc.address_size), pos + enc.address_size


def _string(data: bytes, pos: int, form: int, enc: Encoding, strings: Strings) -> tuple[str, int]:
    if form == Form.STRING:
        return c_string(data, pos)
    if form in (Form.STRP, Form.LINE_STRP):
        table = strings.str if form == Form.STRP else strings.line_str
        return c_string(table, number(data, pos, enc.offset_size))[0], pos + enc.offset_size
    if form == Form.STRX:
        index, pos = read_uleb(data, pos)
    else:
        index, pos = number(data, pos, STRX_SIZES[Form(form)]), pos + STRX_SIZES[Form(form)]
    at = enc.str_offsets_base + index * enc.offset_size
    return c_string(strings.str, number(strings.str_offsets, at, enc.offset_size))[0], pos


def _skip_block(data: bytes, pos: int, form: int, _: Encoding, __: Strings) -> tuple[FormValue, int]:
    if form in (Form.BLOCK, Form.EXPRLOC):
        size, pos = read_uleb(data, pos)
        return None, pos + size
    if form in BLOCK_WIDTHS:
        width = BLOCK_WIDTHS[Form(form)]
        return None, pos + width + number(data, pos, width)
    if form == Form.IMPLICIT_CONST:  # its value is in the abbreviation, not here
        return None, pos
    raise ValueError(f"unsupported DWARF form 0x{form:x}")


FormReader = Callable[[bytes, int, int, Encoding, Strings], tuple[FormValue, int]]
STRING_FORMS = frozenset({Form.STRING, Form.STRP, Form.LINE_STRP, Form.STRX, *STRX_SIZES})
# Which reader takes a form; a form no row matches is a block (or an error).
FORM_READERS: tuple[tuple[Callable[[int, Encoding], bool], FormReader], ...] = (
    (lambda form, _: form in FIXED_SIZES, _fixed),
    (lambda form, _: form in ULEB_FORMS, _uleb),
    (lambda form, _: form == Form.SDATA, _sleb),
    (lambda form, enc: form in OFFSET_FORMS or (form == Form.REF_ADDR and enc.version >= 3), _offset),
    (lambda form, _: form in (Form.ADDR, Form.REF_ADDR), _address),  # DWARF 2's ref_addr is address-sized
    (lambda form, _: form in STRING_FORMS, _string),
)
