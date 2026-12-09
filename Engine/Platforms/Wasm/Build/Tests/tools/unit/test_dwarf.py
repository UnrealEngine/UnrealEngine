"""The DWARF readers: attribute forms, file paths, compile units (including a stale length) and their pairing."""

import pytest

from uewasm.symbols.dwarf_forms import Encoding, FormValue, Strings, read_form
from uewasm.symbols.dwarf_lines import clean_path, file_path, program_offsets
from uewasm.symbols.dwarf_units import CompileUnit, DebugInfo
from uewasm.symbols.line_records import common_folder, pair_units

V4 = Encoding(version=4, address_size=4, offset_size=4)
V5 = Encoding(version=5, address_size=4, offset_size=4)
STRINGS = Strings(str=b"zero\0/Engine/Source\0", line_str=b"T.cpp\0", str_offsets=bytes(8) + b"\x05\0\0\0")


@pytest.mark.parametrize(
    ("data", "form", "enc", "value", "size"),
    [
        (b"\x2a", 0x0B, V4, 42, 1),  # data1
        (b"\x01\x02\x03\x04", 0x06, V4, 0x04030201, 4),  # data4
        (b"\xe5\x8e\x26", 0x0F, V4, 624485, 3),  # udata
        (b"\x7f", 0x0D, V4, -1, 1),  # sdata
        (b"\x10\0\0\0", 0x17, V4, 16, 4),  # sec_offset
        (b"\x10\0\0\0", 0x10, Encoding(2, 4, 4), 16, 4),  # DWARF 2 ref_addr: address-sized
        (b"abc\0", 0x08, V4, "abc", 4),  # string
        (b"\x05\0\0\0", 0x0E, V4, "/Engine/Source", 4),  # strp
        (b"\0\0\0\0", 0x1F, V5, "T.cpp", 4),  # line_strp
        (b"\x00", 0x25, V5, "/Engine/Source", 1),  # strx1 through str_offsets
        (b"\x03abc", 0x18, V4, None, 4),  # exprloc: skipped
        (b"\x0b\x2a", 0x16, V4, 42, 2),  # indirect: data1
    ],
)
def test_forms(data: bytes, form: int, enc: Encoding, value: FormValue, size: int) -> None:
    assert read_form(data, 0, form, enc, STRINGS) == (value, size)


def test_an_unknown_form_is_an_error() -> None:
    with pytest.raises(ValueError):
        read_form(b"\0", 0, 0x7F, V4, STRINGS)


@pytest.mark.parametrize(
    ("name", "folder", "comp_dir", "path"),
    [
        ("T.cpp", "/Engine/Source", "/Engine/Source", "/Engine/Source/T.cpp"),
        ("T.cpp", "Runtime/Core", "/Engine/Source", "/Engine/Source/Runtime/Core/T.cpp"),
        ("/emsdk/system/a.h", "Runtime", "/Engine/Source", "/emsdk/system/a.h"),
        ("../Private/b.cpp", "/Engine/Source/Runtime/Public", "", "/Engine/Source/Runtime/Private/b.cpp"),
        ("c.cpp", "C:\\Work\\Proj", "", "C:/Work/Proj/c.cpp"),
        ("", "/x", "/x", ""),
    ],
)
def test_file_paths(name: str, folder: str, comp_dir: str, path: str) -> None:
    assert file_path(name, folder, comp_dir) == path


@pytest.mark.parametrize(
    ("raw", "clean"),
    [("a/./b", "a/b"), ("a/b/../c", "a/c"), ("../a", "../a"), ("/a//b", "/a/b"), ("a\\b", "a/b")],
)
def test_clean_path(raw: str, clean: str) -> None:
    assert clean_path(raw) == clean


def test_line_programs_are_walked_by_their_lengths() -> None:
    section = (3).to_bytes(4, "little") + b"abc" + (2).to_bytes(4, "little") + b"de" + bytes(4)
    assert program_offsets(section) == [0, 7]


ABBREV = bytes([1, 0x11, 0, 0x10, 0x17, 0x1B, 0x08, 0, 0, 0])  # compile unit: stmt_list, comp_dir


def unit(stmt_list: int, comp_dir: bytes, declared_extra: int = 0) -> bytes:
    body = (4).to_bytes(2, "little") + bytes(4) + b"\x04" + b"\x01" + stmt_list.to_bytes(4, "little") + comp_dir + b"\0"
    return (len(body) + declared_extra).to_bytes(4, "little") + body


def test_compile_units_read_stmt_list_and_folder() -> None:
    info = unit(0, b"/Engine/Source") + unit(40, b"/Project/Source")
    assert DebugInfo(info, ABBREV, Strings()).compile_units() == [
        CompileUnit(4, 0, "/Engine/Source"),
        CompileUnit(4, 40, "/Project/Source"),
    ]


def test_a_stale_unit_length_does_not_lose_the_units_after_it() -> None:
    info = unit(0, b"/Engine/Source", declared_extra=-3) + unit(40, b"/Project/Source")
    units = DebugInfo(info, ABBREV, Strings()).compile_units()
    assert units[-1] == CompileUnit(4, 40, "/Project/Source")


def test_units_pair_with_programs_by_offset() -> None:
    units = [CompileUnit(4, 0, "/a"), CompileUnit(4, 50, "/b")]
    assert pair_units(units, [0, 50]) == {0: units[0], 50: units[1]}


def test_units_pair_in_order_when_their_offsets_are_stale() -> None:
    units = [CompileUnit(4, 0, "/a"), CompileUnit(4, 60, "/b")]
    assert pair_units(units, [0, 50]) == {0: units[0], 50: units[1]}


def test_the_common_folder_is_used_only_when_every_unit_agrees() -> None:
    assert common_folder([CompileUnit(4, 0, "/E"), CompileUnit(4, 1, "/E"), CompileUnit(4, None, "", False)]) == "/E"
    assert common_folder([CompileUnit(4, 0, "/E"), CompileUnit(4, 1, "/P")]) == ""
