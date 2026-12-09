"""serve's decisions: ranges, Brotli choice, the response plan, access rules, ports and --net."""

from http import HTTPStatus

import pytest

from uewasm.serve.access import LogPost, host_allowed, log_post_refusal, origin_allowed, own_hosts, path_refusal
from uewasm.serve.encoding import accepts_brotli
from uewasm.serve.net import NetShape, parse_net
from uewasm.serve.ports import LAUNCHER_FIRST_PORT, LAUNCHER_PORT_COUNT, LAUNCHER_TRIES, launcher_port, ports_to_try
from uewasm.serve.ranges import Span, pick_span
from uewasm.serve.responses import FileFacts, plan_file


@pytest.mark.parametrize(
    ("header", "expected"),
    [
        (None, "whole"),
        ("bytes=0-9", Span(0, 9)),
        ("bytes=10-", Span(10, 99)),
        ("bytes=90-200", Span(90, 99)),
        ("bytes=-10", Span(90, 99)),
        ("bytes=-1000", Span(0, 99)),
        ("bytes=0-0,5-9", "whole"),
        ("items=0-9", "whole"),
        ("bytes=-", "whole"),
        ("bytes=100-", "unsatisfiable"),
        ("bytes=9-3", "unsatisfiable"),
        ("bytes=-0", "unsatisfiable"),
        ("bytes=" + "9" * 5000 + "-", "unsatisfiable"),
    ],
)
def test_range_header_of_a_100_byte_file(header: str | None, expected: object) -> None:
    assert pick_span(header, 100) == expected


# The deploy worker's table: the same header must pick the same body on every host.
ENCODING_CASES: list[tuple[str, list[str], bool]] = [
    ("explicit Brotli", ["br"], True),
    ("ordinary browser", ["gzip, deflate, br"], True),
    ("Brotli refused", ["gzip, br;q=0"], False),
    ("zero decimal quality", ["br;q=0.000"], False),
    ("positive quality", ["br;q=0.5"], True),
    ("uppercase weight", ["br;Q=0"], False),
    ("invalid quality", ["br;q=NaN"], False),
    ("quality above one", ["br;q=2"], False),
    ("negative quality", ["br;q=-1"], False),
    ("case-insensitive coding", ["BR"], True),
    ("unrelated coding", ["zebra"], False),
    ("identity only", ["identity"], False),
    ("empty field", [""], False),
    ("no field", [], False),
    ("wildcard", ["*;q=0.5"], True),
    ("explicit refusal beats wildcard", ["*;q=1, br;q=0"], False),
    ("explicit acceptance beats wildcard", ["*;q=0, br;q=1"], True),
    ("wildcard refused", ["*;q=0"], False),
    ("Brotli in a second field", ["gzip", "br"], True),
    ("refusal in a second field", ["*;q=0.5", "br;q=0"], False),
    ("overlong field", ["gzip," * 1000 + "br"], False),
    ("refusal not overridden by a repeat", ["br;q=0, br"], False),
    ("refusal not overridden by a second q", ["br;q=0;q=1"], False),
]


@pytest.mark.parametrize(("fields", "expected"), [c[1:] for c in ENCODING_CASES], ids=[c[0] for c in ENCODING_CASES])
def test_accept_encoding(fields: list[str], expected: bool) -> None:
    assert accepts_brotli(fields) is expected


WASM = FileFacts("Game.wasm", 100, brotli_size=40)


def test_whole_file_with_brotli_accepted_sends_the_br_sibling() -> None:
    plan = plan_file(WASM, None, ["br"])
    assert (plan.status, plan.brotli, plan.span) == (HTTPStatus.OK, True, Span(0, 39))
    assert plan.headers["Content-Encoding"] == "br"
    assert plan.headers["Vary"] == "Accept-Encoding"
    assert plan.headers["Content-Length"] == "40"
    assert plan.headers["Content-Type"] == "application/wasm"


def test_whole_file_without_brotli_still_varies() -> None:
    plan = plan_file(WASM, None, ["gzip"])
    assert (plan.brotli, plan.headers["Content-Length"], plan.headers["Vary"]) == (False, "100", "Accept-Encoding")
    assert "Content-Encoding" not in plan.headers


def test_a_range_reads_raw_bytes_and_does_not_vary() -> None:
    plan = plan_file(WASM, "bytes=10-19", ["br"])
    assert (plan.status, plan.brotli, plan.span) == (HTTPStatus.PARTIAL_CONTENT, False, Span(10, 19))
    assert plan.headers["Content-Range"] == "bytes 10-19/100"
    assert "Vary" not in plan.headers


def test_an_unsatisfiable_range_is_416_with_the_size() -> None:
    plan = plan_file(FileFacts("a.ucas", 100, None), "bytes=500-", [])
    assert plan.status == HTTPStatus.REQUESTED_RANGE_NOT_SATISFIABLE
    assert plan.headers["Content-Range"] == "bytes */100"


def test_every_file_answer_revalidates_and_takes_ranges() -> None:
    plan = plan_file(FileFacts("index.html", 5, None), None, [])
    assert plan.headers["Cache-Control"] == "no-cache"
    assert plan.headers["Accept-Ranges"] == "bytes"
    assert "Vary" not in plan.headers


@pytest.mark.parametrize(
    ("path", "refused"),
    [
        ("index.html", False),
        ("Game/Binaries/Wasm/Game.wasm", False),
        ("Game/Content/Paks/global.ucas", False),
        (".env", True),
        ("Game/.git/config", True),
        ("Game/../secret.txt", True),
        ("Game/Binaries/Wasm/Game.wasm.br", True),
        ("Game/Binaries/Wasm/Game.WASM.BR", True),
        ("Game/Binaries/Wasm/Game.js.symbols", True),
        ("Game/Binaries/Wasm/Game.wasm.psym", True),
        ("Game/Saved/Logs/Game.log", True),
        ("Manifest_NonUFSFiles_Wasm.txt", True),
        ("Play_Game.bat", True),
    ],
)
def test_path_refusals(path: str, refused: bool) -> None:
    assert (path_refusal(path) is not None) is refused


OWN = frozenset({"localhost", "buildbox", "buildbox.corp.example"})


@pytest.mark.parametrize(
    ("host", "allowed"),
    [
        (None, True),
        ("127.0.0.1:8800", True),
        ("[::1]:8800", True),
        ("192.168.1.20:8800", True),
        ("localhost:8800", True),
        ("LOCALHOST.:8800", True),
        ("buildbox:8800", True),
        ("buildbox.corp.example", True),
        ("evil.example:8800", False),
    ],
)
def test_host_header_against_dns_rebinding(host: str | None, allowed: bool) -> None:
    assert host_allowed(host, OWN) is allowed


@pytest.mark.parametrize(
    ("origin", "host", "allowed"),
    [
        (None, "127.0.0.1:8800", True),
        ("http://127.0.0.1:8800", "127.0.0.1:8800", True),
        ("https://LOCALHOST:8800", "localhost:8800", True),
        ("http://evil.example", "127.0.0.1:8800", False),
        ("http://127.0.0.1:8800", None, False),
    ],
)
def test_origin_must_be_the_pages_own(origin: str | None, host: str | None, allowed: bool) -> None:
    assert origin_allowed(origin, host) is allowed


def test_own_hosts_carry_the_port_unless_it_is_a_default_one() -> None:
    assert own_hosts("127.0.0.1", 8900) == {"127.0.0.1:8900", "localhost:8900", "[::1]:8900"}
    assert "127.0.0.1" in own_hosts("0.0.0.0", 80)
    assert "0.0.0.0:8900" not in own_hosts("0.0.0.0", 8900)


GOOD_POST = LogPost("127.0.0.1", "1", "127.0.0.1:8900", "http://127.0.0.1:8900")
LOG_POST_CASES: list[tuple[str, LogPost, str | None]] = [
    ("the served page", GOOD_POST, None),
    ("no origin (not a browser page)", LogPost("127.0.0.1", "1", "127.0.0.1:8900", None), None),
    ("another computer", LogPost("192.168.1.9", "1", "127.0.0.1:8900", None), "not from this computer"),
    ("no log header", LogPost("127.0.0.1", None, "127.0.0.1:8900", None), "no X-UE-Log: 1 header"),
    ("a rebound host", LogPost("127.0.0.1", "1", "evil.example:8900", None), "Host is not this server"),
    ("another site", LogPost("::1", "1", "127.0.0.1:8900", "http://evil.example"), "Origin is another site"),
]


@pytest.mark.parametrize(("post", "reason"), [c[1:] for c in LOG_POST_CASES], ids=[c[0] for c in LOG_POST_CASES])
def test_who_may_post_the_log(post: LogPost, reason: str | None) -> None:
    assert log_post_refusal(post, own_hosts("127.0.0.1", 8900)) == reason


@pytest.mark.parametrize(
    ("port", "tries", "expected"),
    [
        (8900, 1, [8900]),
        (8910, 3, [8910, 8911, 8912, 0]),
        (0, 5, [0]),
    ],
)
def test_ports_to_try(port: int, tries: int, expected: list[int]) -> None:
    assert ports_to_try(port, tries) == expected


def test_launcher_port_is_fnv1a_over_the_contract_range() -> None:
    # FNV-1a of "lyra" is 0xc9767ed7, and 0xc9767ed7 % 80 == 55: the port UAT gives the Lyra launcher.
    assert launcher_port("Lyra") == LAUNCHER_FIRST_PORT + 55
    assert (LAUNCHER_FIRST_PORT, LAUNCHER_PORT_COUNT, LAUNCHER_TRIES) == (8910, 80, 10)


@pytest.mark.parametrize(
    ("text", "expected"),
    [
        ("none", None),
        ("50mbit", NetShape(50e6 / 8, 0.04)),
        ("20/30", NetShape(20e6 / 8, 0.03)),
        ("20:30", NetShape(20e6 / 8, 0.03)),
        ("8mbit/0", NetShape(1e6, 0.0)),
    ],
)
def test_net_profiles(text: str, expected: NetShape | None) -> None:
    assert parse_net(text) == expected


@pytest.mark.parametrize("text", ["0/20", "fast", "10/-5"])
def test_bad_net_profiles_are_refused(text: str) -> None:
    with pytest.raises(ValueError):
        parse_net(text)
