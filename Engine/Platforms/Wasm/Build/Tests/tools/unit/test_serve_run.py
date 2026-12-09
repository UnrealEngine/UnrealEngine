"""serve's run tracking: the session grace period and the game's end line and exit code."""

import pytest

from uewasm.serve.game_run import GameRun, RunState, end_code, output_lines
from uewasm.serve.sessions import SessionState, SessionTracker


def test_a_server_no_page_reached_never_expires() -> None:
    sessions = SessionTracker(grace_s=10)
    assert not sessions.expired(now=1e9)
    assert sessions.state == SessionState.WAITING


def test_a_reload_within_the_grace_period_keeps_the_server() -> None:
    sessions = SessionTracker(grace_s=10)
    sessions.opened()
    sessions.closed(now=100)
    assert not sessions.expired(now=105)
    sessions.opened()
    assert sessions.state == SessionState.OPEN
    assert not sessions.expired(now=200)


def test_the_last_page_closing_expires_after_the_grace_period() -> None:
    sessions = SessionTracker(grace_s=10)
    sessions.opened()
    sessions.opened()
    sessions.closed(now=100)
    assert sessions.state == SessionState.OPEN
    sessions.closed(now=101)
    assert not sessions.expired(now=110.9)
    assert sessions.expired(now=111)
    sessions.opened()
    assert sessions.state == SessionState.EXPIRED


def test_only_this_servers_id_or_none_is_accepted() -> None:
    sessions = SessionTracker(grace_s=10)
    assert sessions.accepts("")
    assert sessions.accepts(sessions.server_id)
    assert not sessions.accepts("an-earlier-run")


@pytest.mark.parametrize(
    ("line", "code"),
    [
        ("UE_RUN DONE 0", 0),
        ("UE_RUN DONE 7  ", 7),
        ("HARNESS EXIT -1", -1),
        ('UE_RUN ERROR {"stop": "gpu"}', 1),
        ("HARNESS ABORT watchdog", 1),
        ("LogTemp: UE_RUN DONE 0", None),
        ("UE_RUN DONE soon", None),
        ("UE_RUN READY", None),
    ],
)
def test_end_lines(line: str, code: int | None) -> None:
    assert end_code(line) == code


@pytest.mark.parametrize(
    ("posted", "lines"),
    [
        ("one\n", ["one"]),
        ("one\n\ttwo", ["one", "\ttwo"]),
        ("args: -testexit=Done -log", ["args: -testexit (not shown) -log"]),
        ('args: -testexit="All Done" -log', ["args: -testexit (not shown) -log"]),
    ],
)
def test_output_lines(posted: str, lines: list[str]) -> None:
    assert output_lines(posted) == lines


def test_the_first_end_line_sets_the_exit_code() -> None:
    printed: list[str] = []
    run = GameRun(printed.extend)
    run.post("LogInit: hello\n")
    assert run.state == RunState.RUNNING
    run.post("UE_RUN DONE 3\nUE_RUN ERROR late\n")
    run.post("HARNESS EXIT 9\n")
    assert (run.state, run.code, run.ended.is_set()) == (RunState.ENDED, 3, True)
    assert printed == ["LogInit: hello", "UE_RUN DONE 3", "UE_RUN ERROR late", "HARNESS EXIT 9"]
