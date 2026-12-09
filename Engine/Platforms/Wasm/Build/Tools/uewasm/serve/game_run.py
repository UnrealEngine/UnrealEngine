"""`--game-run`: the page's console lines go to stdout, where UAT reads them as the client's output, and the first
end line decides the server's exit code."""

from __future__ import annotations

import re
import threading
from collections.abc import Callable
from enum import Enum

from uewasm.lib import contract

_PAGE_LOG = contract.load().raw["log"]["page"]
_ERROR_EXIT: int = contract.load().exit_codes["error"]
# "UE_RUN DONE <code>" and "HARNESS EXIT <code>" carry the game's code; an error or abort line means the page's
# error card, which exits with the error code. Each must be a line of its own.
_END_WITH_CODE = re.compile(rf"^(?:{re.escape(_PAGE_LOG['done'])}|{re.escape(_PAGE_LOG['exit'])}) (-?\d+)\s*$")
_END_WITH_ERROR = re.compile(rf"^(?:{re.escape(_PAGE_LOG['error'])}|{re.escape(_PAGE_LOG['abort'])})\b")
# UAT ignores any output line holding "-testexit=", so an echoed command line would hide the test-exit phrase in it.
_TEST_EXIT_ARG = re.compile(r'-testexit=(?:(\\?")(?:(?!\1).)*\1|\S+)')


def end_code(line: str) -> int | None:
    """The exit code a line ends the game with, or None if it is not an end line."""
    if match := _END_WITH_CODE.match(line):
        return int(match.group(1))
    return _ERROR_EXIT if _END_WITH_ERROR.match(line) else None


def output_lines(posted: str) -> list[str]:
    """One posted console call per line; a console line's own breaks arrive as tab-led continuation lines."""
    text = posted.removesuffix("\n")
    return [_TEST_EXIT_ARG.sub("-testexit (not shown)", line) for line in text.split("\n")]


class RunState(Enum):
    RUNNING = "the game has not printed an end line"
    ENDED = "the game ended; `code` holds its exit code"


class GameRun:
    """Thread-safe: posts arrive on several connections, and their lines must not interleave."""

    def __init__(self, write: Callable[[list[str]], None]) -> None:
        self._write = write
        self._lock = threading.Lock()
        self.state = RunState.RUNNING
        self.code: int | None = None
        self.ended = threading.Event()

    def post(self, posted: str) -> None:
        with self._lock:
            lines = output_lines(posted)
            self._write(lines)
            if self.state == RunState.RUNNING:
                self._end([end_code(line) for line in lines])

    def _end(self, codes: list[int | None]) -> None:
        code = next((c for c in codes if c is not None), None)
        if code is not None:
            self.state, self.code = RunState.ENDED, code
            self.ended.set()
