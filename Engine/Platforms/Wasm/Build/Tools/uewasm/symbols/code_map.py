"""Moves code offsets from the debug .wasm to the shipped .wasm of the same link.

Keeping DWARF makes Binaryen keep local declarations in source order, so a function's locals can be numbered
differently in the two files. The instructions must otherwise match one to one; anything else means the two files
are from different links, and the tool stops rather than write wrong lines.
"""

from __future__ import annotations

import bisect
from array import array

from uewasm.lib.wasm_binary import FunctionBody, Module, read_uleb
from uewasm.symbols.instructions import LOCAL_OPCODES, instruction_offsets


class NotSameLink(ValueError):
    """The debug .wasm is not from the link of the shipped .wasm."""


class LocalRenaming:
    """A one-to-one renumbering of declared locals; parameters keep their index."""

    def __init__(self, params: int | None) -> None:
        self._params = params
        self._there_to_here: dict[int, int] = {}
        self._here_to_there: dict[int, int] = {}

    def agrees(self, there: int, here: int) -> bool:
        if self._params is not None and (there < self._params or here < self._params) and there != here:
            return False
        return (
            self._there_to_here.setdefault(there, here) == here and self._here_to_there.setdefault(here, there) == there
        )


class CodeMap:
    def __init__(self, debug: Module, shipped: Module) -> None:
        if len(debug.bodies) != len(shipped.bodies) or debug.imported_functions != shipped.imported_functions:
            raise NotSameLink(
                f"{len(debug.bodies)} defined and {debug.imported_functions} imported functions in the debug .wasm, "
                f"{len(shipped.bodies)} and {shipped.imported_functions} in the shipped one"
            )
        self.debug, self.shipped = debug, shipped
        # Per function whose bytes differ: the instruction offsets in each file. Same-byte functions just shift.
        self._tables: dict[int, tuple[array[int], array[int]]] = {}
        for i, (there, here) in enumerate(zip(debug.bodies, shipped.bodies, strict=True)):
            if debug.data[there.body : there.end] != shipped.data[here.body : here.end]:
                self._tables[i] = self._match(i, there, here)

    def _match(self, i: int, there: FunctionBody, here: FunctionBody) -> tuple[array[int], array[int]]:
        index = i + self.debug.imported_functions
        a = instruction_offsets(self.debug.data, there.body, there.end)
        b = instruction_offsets(self.shipped.data, here.body, here.end)
        params = _params(self.shipped, i)
        if len(a) != len(b) or params != _params(self.debug, i):
            raise NotSameLink(f"function {index} has a different instruction or parameter count")
        renaming = LocalRenaming(params)
        for k, (x, y) in enumerate(zip(a, b, strict=True)):
            x_end = a[k + 1] if k + 1 < len(a) else there.end
            y_end = b[k + 1] if k + 1 < len(b) else here.end
            if not self._same(renaming, x, x_end, y, y_end):
                raise NotSameLink(f"function {index} differs at instruction {k} (0x{x:x} there, 0x{y:x} here)")
        return array("Q", a), array("Q", b)

    def _same(self, renaming: LocalRenaming, x: int, x_end: int, y: int, y_end: int) -> bool:
        there, here = self.debug.data, self.shipped.data
        if there[x] != here[y]:
            return False
        if there[x] not in LOCAL_OPCODES:
            return there[x:x_end] == here[y:y_end]
        return renaming.agrees(read_uleb(there, x + 1)[0], read_uleb(here, y + 1)[0])

    def to_shipped(self, offset: int, func: int) -> int:
        """A debug-file offset inside function `func` as a shipped-file offset. Inside an instruction, as far into
        the shipped one as its length allows (its immediate may be shorter)."""
        there, here = self.debug.bodies[func], self.shipped.bodies[func]
        table = self._tables.get(func)
        if table is None:
            return offset - there.body + here.body
        a, b = table
        k = bisect.bisect_right(a, offset) - 1
        if k < 0:
            return here.body  # in the local declarations
        size = (b[k + 1] if k + 1 < len(b) else here.end) - b[k]
        return b[k] + min(offset - a[k], size - 1)

    def end_to_shipped(self, offset: int, func: int) -> int:
        """The exclusive end of a range in function `func`, in the shipped file."""
        there, here = self.debug.bodies[func], self.shipped.bodies[func]
        if offset >= there.end:
            return here.end
        table = self._tables.get(func)
        if table is None:
            return offset - there.body + here.body
        a, b = table
        k = bisect.bisect_left(a, offset)
        return b[k] if k < len(a) and a[k] == offset else self.to_shipped(offset, func)


def _params(module: Module, func: int) -> int | None:
    counts = module.param_counts
    return counts[func] if counts is not None and func < len(counts) else None
