import pytest
import wasm_builder as w

from uewasm.lib.wasm_binary import (
    WasmFormatError,
    code_hash,
    function_names,
    parse_module,
    read_sleb,
    read_uleb,
    sections,
)


@pytest.mark.parametrize(
    ("encoded", "value"),
    [
        (b"\x00", 0),
        (b"\x7f", 127),
        (b"\x80\x01", 128),
        (b"\xe5\x8e\x26", 624485),
        (b"\xff\xff\xff\xff\x0f", 0xFFFFFFFF),
    ],
)
def test_unsigned_leb128(encoded: bytes, value: int) -> None:
    assert read_uleb(encoded, 0) == (value, len(encoded))


@pytest.mark.parametrize(
    ("encoded", "value"),
    [(b"\x00", 0), (b"\x3f", 63), (b"\x7f", -1), (b"\x40", -64), (b"\x80\x7f", -128), (b"\xc0\xbb\x78", -123456)],
)
def test_signed_leb128(encoded: bytes, value: int) -> None:
    assert read_sleb(encoded, 0) == (value, len(encoded))


def test_a_cut_off_leb128_is_a_format_error() -> None:
    with pytest.raises(WasmFormatError):
        read_uleb(b"\x80\x80", 0)


def test_sections_are_listed_in_file_order() -> None:
    data = w.module(w.types(([], [])), w.functions(0), w.code(w.body([], b"\x0b")))
    assert [s.id for s in sections(data)] == [1, 3, 10]


@pytest.mark.parametrize(
    ("data", "why"),
    [
        (b"\0wsm\x01\0\0\0", "no header"),
        (b"\0asm\x01\0\0\0" + b"\x01\x05\x00", "section past the end"),
    ],
)
def test_malformed_modules_are_refused(data: bytes, why: str) -> None:
    with pytest.raises(WasmFormatError):
        sections(data)


CODE = w.code(w.body([], b"\x01\x0b"))
BASE = [w.types(([], [])), w.functions(0)]


def test_code_hash_ignores_data_and_custom_sections() -> None:
    plain = w.module(*BASE, CODE)
    stamped = w.module(*BASE, CODE, w.data(b"built at 12:00"), w.names({0: "main"}))
    assert code_hash(plain) == code_hash(stamped)


def test_code_hash_changes_with_the_code() -> None:
    other = w.code(w.body([], b"\x01\x01\x0b"))
    assert code_hash(w.module(*BASE, CODE)) != code_hash(w.module(*BASE, other))


def test_a_module_reads_imports_bodies_params_and_names() -> None:
    data = w.module(
        w.types(([w.I32, w.I64], []), ([], [])),
        w.imports(("env", "f", 1)),
        w.functions(0, 1),
        w.memory(0),
        w.code(w.body([], b"\x0b"), w.body([(2, w.I32)], b"\x01\x0b")),
        w.names({0: "env.f", 2: "Second"}),
    )
    module = parse_module(data)
    assert module.imported_functions == 1
    assert module.param_counts == [2, 0]
    assert not module.memory64
    assert [b.end - b.body for b in module.bodies] == [2, 5]  # local groups, then code
    assert function_names(module) == {0: "env.f", 2: "Second"}
    assert module.function_at(module.bodies[1].body + 1) == 1
    assert module.function_at(module.code_offset) is None


@pytest.mark.parametrize(
    "memory_section",
    [w.memory(0x04), w.section(2, w.vec([w.name("env") + w.name("memory") + b"\x02\x04\x01"]))],
    ids=["defined", "imported"],
)
def test_memory64_is_seen_defined_or_imported(memory_section: bytes) -> None:
    data = w.module(w.types(([], [])), memory_section, w.functions(0), CODE)
    assert parse_module(data).memory64


def test_a_module_without_code_is_refused() -> None:
    with pytest.raises(WasmFormatError):
        parse_module(w.module(w.types(([], []))))
