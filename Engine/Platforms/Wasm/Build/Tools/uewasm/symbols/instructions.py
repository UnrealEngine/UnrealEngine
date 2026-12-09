"""Where each instruction of a function body starts. Only the immediates' lengths matter here, not their values."""

from __future__ import annotations

from collections.abc import Callable

from uewasm.lib.wasm_binary import WasmFormatError, read_uleb, skip_leb, skip_value_type

Skip = Callable[[bytes, int], int]  # (data, position after the opcode) -> position after the immediates

BLOCK_EMPTY = 0x40
SHORT_VALUE_TYPES = range(0x6A, 0x80)  # a block type that is one value type byte
MULTI_MEMORY_FLAG = 0x40  # in a memarg's alignment: a memory index follows
LOCAL_OPCODES = frozenset({0x20, 0x21, 0x22})  # local.get, local.set, local.tee
CATCH_WITH_TAG = (0, 1)  # try_table catch kinds that name a tag before the label


def _none(_: bytes, pos: int) -> int:
    return pos


def _leb(data: bytes, pos: int) -> int:
    return skip_leb(data, pos)


def _two_lebs(data: bytes, pos: int) -> int:
    return skip_leb(data, skip_leb(data, pos))


def _memarg(data: bytes, pos: int) -> int:
    align, pos = read_uleb(data, pos)
    if align & MULTI_MEMORY_FLAG:
        pos = skip_leb(data, pos)
    return skip_leb(data, pos)


def _block_type(data: bytes, pos: int) -> int:
    if data[pos] == BLOCK_EMPTY or data[pos] in SHORT_VALUE_TYPES:
        return pos + 1
    return skip_value_type(data, pos) if data[pos] in (0x63, 0x64) else skip_leb(data, pos)  # else a type index


def _fixed(size: int) -> Skip:
    return lambda _, pos: pos + size


def _br_table(data: bytes, pos: int) -> int:
    count, pos = read_uleb(data, pos)
    for _ in range(count + 1):  # the labels and the default
        pos = skip_leb(data, pos)
    return pos


def _typed_select(data: bytes, pos: int) -> int:
    count, pos = read_uleb(data, pos)
    for _ in range(count):
        pos = skip_value_type(data, pos)
    return pos


def _try_table(data: bytes, pos: int) -> int:
    count, pos = read_uleb(data, _block_type(data, pos))
    for _ in range(count):
        kind, pos = data[pos], pos + 1
        if kind in CATCH_WITH_TAG:
            pos = skip_leb(data, pos)
        pos = skip_leb(data, pos)
    return pos


# 0xFC (bulk memory, saturating truncation): sub-opcode -> number of LEB immediates; unlisted ones have none.
_FC_LEBS = {8: 2, 9: 1, 10: 2, 11: 1, 12: 2, 13: 1, 14: 2, 15: 1, 16: 1, 17: 1}


def _prefix_fc(data: bytes, pos: int) -> int:
    sub, pos = read_uleb(data, pos)
    for _ in range(_FC_LEBS.get(sub, 0)):
        pos = skip_leb(data, pos)
    return pos


def _prefix_fd(data: bytes, pos: int) -> int:
    """SIMD: loads and stores take a memarg, v128.const and shuffle 16 bytes, lane ops one lane byte."""
    sub, pos = read_uleb(data, pos)
    if sub <= 11 or sub in (92, 93):
        return _memarg(data, pos)
    if sub in (12, 13):
        return pos + 16
    if 21 <= sub <= 34:
        return pos + 1
    if 84 <= sub <= 91:
        return _memarg(data, pos) + 1
    return pos


def _prefix_fe(data: bytes, pos: int) -> int:
    """Threads: atomic.fence takes one byte; every other atomic op a memarg."""
    sub, pos = read_uleb(data, pos)
    return pos + 1 if sub == 3 else _memarg(data, pos)


def _table() -> dict[int, Skip]:
    table: dict[int, Skip] = {}
    for op in (0x00, 0x01, 0x05, 0x0A, 0x0B, 0x0F, 0x19, 0x1A, 0x1B, 0xD1, 0xD3, 0xD4, *range(0x45, 0xC5)):
        table[op] = _none
    for op in (0x02, 0x03, 0x04, 0x06):  # block, loop, if, try
        table[op] = _block_type
    leb_ops = (
        0x07,
        0x08,
        0x09,
        0x0C,
        0x0D,
        0x10,
        0x12,
        0x14,
        0x15,
        0x18,
        0x3F,
        0x40,
        0x41,
        0x42,
        0xD0,
        0xD2,
        0xD5,
        0xD6,
    )
    for op in (*leb_ops, *range(0x20, 0x27)):  # 0x41/0x42 are signed, but a LEB's length rule is the same
        table[op] = _leb
    for op in range(0x28, 0x3F):  # loads and stores
        table[op] = _memarg
    table |= {0x11: _two_lebs, 0x13: _two_lebs, 0x43: _fixed(4), 0x44: _fixed(8), 0x0E: _br_table}
    table |= {0x1C: _typed_select, 0x1F: _try_table, 0xFC: _prefix_fc, 0xFD: _prefix_fd, 0xFE: _prefix_fe}
    return table


IMMEDIATES = _table()


def instruction_offsets(data: bytes, body: int, end: int) -> list[int]:
    """File offsets of a body's instructions, after its local declarations."""
    groups, pos = read_uleb(data, body)
    for _ in range(groups):
        pos = skip_value_type(data, skip_leb(data, pos))
    offsets: list[int] = []
    while pos < end:
        offsets.append(pos)
        skip = IMMEDIATES.get(data[pos])
        if skip is None:
            raise WasmFormatError(f"unknown opcode 0x{data[pos]:02x} at byte {pos}")
        pos = skip(data, pos + 1)
    return offsets
