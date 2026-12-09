"""Builds small WebAssembly modules byte by byte for tests."""

from __future__ import annotations

VERSION = b"\x01\0\0\0"
FUNC_TYPE = b"\x60"
I32, I64 = b"\x7f", b"\x7e"


def uleb(value: int) -> bytes:
    out = bytearray()
    while True:
        byte, value = value & 0x7F, value >> 7
        out.append(byte | (0x80 if value else 0))
        if not value:
            return bytes(out)


def sleb(value: int) -> bytes:
    out = bytearray()
    while True:
        byte, value = value & 0x7F, value >> 7
        done = (value == 0 and not byte & 0x40) or (value == -1 and byte & 0x40)
        out.append(byte | (0 if done else 0x80))
        if done:
            return bytes(out)


def vec(items: list[bytes]) -> bytes:
    return uleb(len(items)) + b"".join(items)


def name(text: str) -> bytes:
    raw = text.encode()
    return uleb(len(raw)) + raw


def section(section_id: int, payload: bytes) -> bytes:
    return bytes([section_id]) + uleb(len(payload)) + payload


def custom(section_name: str, payload: bytes) -> bytes:
    return section(0, name(section_name) + payload)


def module(*sections: bytes) -> bytes:
    return b"\0asm" + VERSION + b"".join(sections)


def types(*signatures: tuple[list[bytes], list[bytes]]) -> bytes:
    return section(1, vec([FUNC_TYPE + vec(params) + vec(results) for params, results in signatures]))


def imports(*functions: tuple[str, str, int]) -> bytes:
    return section(2, vec([name(m) + name(f) + b"\x00" + uleb(t) for m, f, t in functions]))


def functions(*type_indices: int) -> bytes:
    return section(3, vec([uleb(t) for t in type_indices]))


def memory(flags: int, minimum: int = 1) -> bytes:
    return section(5, vec([uleb(flags) + uleb(minimum)]))


def body(locals_: list[tuple[int, bytes]], code: bytes) -> bytes:
    """A function body: local declaration groups (count, type), then the code, which must end with 0x0b."""
    inner = vec([uleb(count) + kind for count, kind in locals_]) + code
    return uleb(len(inner)) + inner


def code(*bodies: bytes) -> bytes:
    return section(10, vec(list(bodies)))


def data(payload: bytes) -> bytes:
    return section(11, vec([b"\x00\x41\x00\x0b" + uleb(len(payload)) + payload]))


def names(functions_by_index: dict[int, str]) -> bytes:
    entries = vec([uleb(i) + name(n) for i, n in sorted(functions_by_index.items())])
    return custom("name", b"\x01" + uleb(len(entries)) + entries)
