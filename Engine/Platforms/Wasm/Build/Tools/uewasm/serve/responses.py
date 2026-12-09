"""What to answer for a file request: status, which body (the file or its .br sibling), which bytes, and the headers.

The headers every response carries (cross-origin isolation, nosniff) are added by the handler, not here.
"""

from __future__ import annotations

from dataclasses import dataclass
from email.utils import formatdate
from http import HTTPStatus

from uewasm.lib import contract
from uewasm.serve.encoding import accepts_brotli
from uewasm.serve.ranges import Span, pick_span


@dataclass(frozen=True)
class FileFacts:
    name: str
    size: int
    brotli_size: int | None  # size of a .br sibling at least as new as the file, else None
    modified_ns: int = 0  # the file's modification time; with the size and body it makes the validator


@dataclass(frozen=True)
class FilePlan:
    status: HTTPStatus
    brotli: bool  # send the .br sibling's bytes
    span: Span | None  # bytes of the chosen body to send; None sends nothing
    headers: dict[str, str]


def plan_file(
    facts: FileFacts, range_header: str | None, accept_encoding: list[str], if_none_match: str | None = None
) -> FilePlan:
    # A range reads raw bytes, so the .br is only for whole-file requests; then the answer depends on Accept-Encoding.
    varies = facts.brotli_size is not None and not range_header
    brotli = varies and accepts_brotli(accept_encoding)
    size = facts.brotli_size if brotli and facts.brotli_size is not None else facts.size
    span = "whole" if brotli else pick_span(range_header, size)
    # Local stages change under the server (update-binaries), so every file is revalidated.
    headers = {**contract.load().headers_revalidate, "Accept-Ranges": "bytes"}
    # Validators let a revalidation of an unchanged file end in 304 instead of resending it.
    etag = f'W/"{facts.size:x}-{facts.modified_ns:x}{"-br" if brotli else ""}"'
    headers |= {"ETag": etag, "Last-Modified": formatdate(facts.modified_ns / 1e9, usegmt=True)}
    if varies:
        headers["Vary"] = "Accept-Encoding"
    if not range_header and _matches(if_none_match, etag):
        return FilePlan(HTTPStatus.NOT_MODIFIED, False, None, headers)
    if span == "unsatisfiable":
        headers |= {"Content-Range": f"bytes */{size}", "Content-Length": "0"}
        return FilePlan(HTTPStatus.REQUESTED_RANGE_NOT_SATISFIABLE, False, None, headers)
    headers["Content-Type"] = contract.mime_type(facts.name)
    if brotli:
        headers["Content-Encoding"] = "br"
    if span == "whole":
        headers["Content-Length"] = str(size)
        return FilePlan(HTTPStatus.OK, brotli, Span(0, size - 1), headers)
    headers |= {"Content-Range": f"bytes {span.first}-{span.last}/{size}", "Content-Length": str(span.length)}
    return FilePlan(HTTPStatus.PARTIAL_CONTENT, False, span, headers)


def _matches(if_none_match: str | None, etag: str) -> bool:
    """If-None-Match holds a list of validators, or *; weak comparison, as GET allows."""
    if not if_none_match:
        return False
    strip = etag.removeprefix("W/")
    return any(
        tag.strip() in ("*", etag, strip) or tag.strip().removeprefix("W/") == strip for tag in if_none_match.split(",")
    )
