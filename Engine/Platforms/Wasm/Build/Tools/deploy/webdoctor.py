#!/usr/bin/env python3
# Copyright Epic Games, Inc. All Rights Reserved.
"""Does a host serve a Wasm stage the way the page and the engine need? Checks a served stage by the URL players open:
  - the page: that URL as given (its query included: page arguments such as ?sw=0 change what the page does), after
    redirects as browsers follow them (301, 302, 303, 307, 308). Every later URL is taken in one folder, the anchor: the
    folder the page's final URL resolves its relative URLs against (a folder URL without its slash resolves against its
    parent), or the given URL as a folder when the page is not a 200 HTML page (a last segment with a dot, such as
    index.html, as the folder it is in). <anchor>index.html must serve the same page: 200 HTML with the same first ue-*
    metas (a page built per request differs byte for byte). The page: 200, text/html, not cached as immutable, and
    cross-origin isolated: a secure context (https, or http from a loopback host) with Cross-Origin-Opener-Policy
    same-origin and Cross-Origin-Embedder-Policy require-corp (or credentialless), sent by the host or, for a page with
    <meta name="ue-sw-isolation" content="1"> (the setting bInjectIsolationHeaders, for hosts that cannot send headers),
    added by its service worker: sw.js?isolate=1 served as JavaScript without a redirect, wasm-cache.json not
    {"sw": "off"}, a page URL without ?sw=0 (that page registers no worker) and a page at <anchor> or <anchor>index.html
    (the only two paths the worker isolates, sw.js isGamePage()). Both routes isolate a top-level page; a page shown in another site's iframe is isolated only when that
    site is
  - sw.js (sw.js?isolate=1 for such a page): a JavaScript type, without a redirect (the browser fetches a service worker
    script with redirect mode "error")
  - wasm-cache.json read as the page and its data cache read it (sw.js): every entry an object with a string url (the page
    reads each entry's fields); an entry is served by the data cache when its url and sha1 are both set (indexManifest()),
    and a size it compares is one that is set (fill(): entry.size && blob.size !== entry.size), which must then be a byte
    count. {"sw": "off"} (the host's kill switch) or no list: the page runs without the data cache, and the probes take
    the engine's files from wasm-manifest.json, which the page needs either way
  - the game script, named as the page names it: the listed <ue-project>/Binaries/Wasm/<ue-game, else ue-project>.js or
    <Game>-Wasm-<Config>.js; with the kill switch, or a list that names none, the first of <Game>.js, <Game>-Wasm-Shipping.js,
    -Test.js and -DebugGame.js the host answers a HEAD for (else <Game>.js, UE-412638); and loaded as the page loads it: from its fetch() Blob when the script reads
    Module.mainScriptUrlOrBlob (CORS for the page when it is on another origin), else by URL, which needs a JavaScript type
    and the page's origin (the engine's pthread Workers start from that URL, and a Worker loads only its own origin's);
    a listed script hashes to its listed sha1
  - the game's .wasm, the one the glue asks for (locateFile("<name>.wasm") in the script, else the script's name with
    .wasm), as the list gives it or at its own URL: application/wasm; the page fetches it with CORS, so on the page's
    origin nothing more, on another origin (a redirect) Access-Control-Allow-Origin for the page; a whole-file GET whose
    decoded length is its listed size
  - not yet judged: webdoctor does not hash a whole .wasm or compare a whole game script's listed size, and without
    --hash-containers it reads a game script listed with parts as 2-byte ranges, unhashed. With the data cache, the
    page refuses each of these when the file is listed with a 40-hex sha1: a code file (a .js or .wasm under
    Binaries/Wasm) whose size or sha1 differs from the list is fetched once more, and the page stops if it still
    differs; without the data cache the page itself checks only the game script
  - bodies webdoctor hashes or sizes (the game script, the whole .wasm, whole .wasm parts) are requested offering gzip and
    deflate only and decoded, so every Python reads the same bytes; a coding webdoctor did not offer is noted, not judged,
    and a body that does not decode fails. A gzip body is decoded to its first member, as Chromium and Firefox decode it
    (they drop the bytes after it): the listed size or sha1 judges that member, the bytes after it are a note when the
    first member passes, and a body with bytes after its first member fails when no listed size or sha1 judges it. A
    listed "br" (the staged .br's size) is judged by a GET offering br: a br answer
    of another length fails on a host that sent the plain GET with no Content-Encoding (a host of stored files, whose .br
    browsers get) and is a note on one that compressed it on the fly
  - every entry listed with "parts" (a host's per-file limit) is hosted only as its parts, which the data cache fetches in
    order and joins (sw.js fetchWhole()), so the entry needs a url and a sha1, a list of parts and no "late" tag (the page
    stops on a late file in parts). Each part webdoctor can build as the page does (a url of plain segments and a
    40-hex sha1; any other part fails by name) answers at <folder><url>?v=<sha1>, not with an HTML page, with its listed
    size, on the page's origin or allowing the page, and the parts add up to the entry's listed size. The .wasm's parts
    are read whole (each decoded to its listed size, at most the .wasm's, and one byte) and joined, and the joined bytes
    hash to the .wasm's sha1 when it is 40 hex digits (sw.js fill() hashes a code file as it arrives: its hasher gate
    and differs()); a container's parts are read as a 2-byte
    range each (without Content-Encoding, as every range answer), sized by their
    Content-Range (or a 200's Content-Length), and their contents are not hashed unless --hash-containers reads them
    whole as the .wasm's are (a stale part of the right size is what a partial redeploy leaves)
  - COOP, COEP and Access-Control-Allow-Origin are judged
    as the browser reads them (every line of one name joined with ", "), and wasm-cache.json is decoded as the page's
    Response.json() decodes it (one leading UTF-8 BOM dropped)
  - a container (the first listed one of at least 4 MiB, else the largest), read as the engine reads it, with
    Accept-Encoding identity as browsers send with a Range: a 4 MiB range (its body read only on a 206), a 256 KiB range
    and a 1-byte range at offset 0 each answer 206 with the right Content-Range (its size after the slash included), the
    right number of bytes and no Content-Encoding (a compressed range breaks the engine's reads); an unaligned 64 KiB range
    inside it (IoStore reads start anywhere) answers 206 with that range and the file's bytes there. No HEAD: the game
    never sends one for a container (the size read above is how the engine learns a size)
  - a file the engine's fetch backend reads (a listed Content/Paks file that is not a .ucas, the first one smaller than two
    chunks if there is one): its first read, two chunks from byte 0 (1 MiB chunks, 256 KiB for a file listed "late"),
    answers its start: a 206 ending at the file's last byte when the file is shorter, or a 200 of the whole file (read
    to the range and one byte, judged on its length), never a 416 for a non-empty file (the engine would read it as empty)
  - a request that fails, is cut short or answers another status than the one asked for fails every check made from it,
    with the reason
  - a <dir>//<name> URL (the engine's fetch backend asks for it) answers like the normal one

    python webdoctor.py <the URL players open, e.g. https://game.example.com/v2/> [--json report.json] [--hash-containers]
    python webdoctor.py --self-test      (also runs the engine's ../web/serve.py as one of its correct hosts, and checks
                                          that the page rules it copies are still those of ../../Template)

Read-only HTTP GET requests; nothing is uploaded. Exit 0 when every check passes, 1 otherwise. Stdlib only.
"""
import argparse
import gzip
import hashlib
import html.parser
import http.client
import http.server
import ipaddress
import json
import os
import re
import sys
import tempfile
import threading
import urllib.error
import urllib.parse
import urllib.request
import zlib

JS_TYPES = ('text/javascript', 'application/javascript', 'application/x-javascript')
# The engine's reads of a container, which the Range probes copy (WasmIoWorker.cpp): FirstFetch's 1-byte read (bytes=0-0)
# whose Content-Range total gives a .ucas's size, IoStore blocks of 256 KiB, and FetchRanges' requests of those blocks
# merged up to 4 MiB. Browsers send every request that has a Range with Accept-Encoding: identity (Fetch standard)
BLOCK_BYTES = 256 * 1024
MERGED_BYTES = 4 * 1024 * 1024
# FetchRanges reads IoStore blocks wherever they start: the unaligned probe reads UNALIGNED_BYTES from UNALIGNED_OFFSET.
# The fetch backend (WasmStartup.cpp) reads files in chunks of FETCH_CHUNK_BYTES (LATE_CHUNK_BYTES for late files), and
# its first read of a file (FirstFetch) asks for two chunks from byte 0, past the end of a shorter file
UNALIGNED_OFFSET = 128 * 1024 + 1
UNALIGNED_BYTES = 64 * 1024
FETCH_CHUNK_BYTES = 1024 * 1024
LATE_CHUNK_BYTES = 256 * 1024
RANGE_HEADERS = {'Accept-Encoding': 'identity'}
# sw.js MAX_CACHED_FILE_BYTES: a larger file is never stored or joined from its parts (cacheable()); its reads go to its own URL
DATA_CACHE_MAX_BYTES = 1024 * 1024 * 1024
ERROR = '(error)'   # the key request() reports a failed connection under (no header name can hold parentheses)
# Headers the browser reads as the joined list of all their lines (Fetch's "get") and judges as one value
JOINED = ('cross-origin-opener-policy', 'cross-origin-embedder-policy', 'access-control-allow-origin')


def mixed(page, url):
    """Would the browser block a fetch of url made by page as mixed content? Yes when the page is on an https origin and
    url is not potentially trustworthy (http to a host that is not loopback). A top-level navigation is never mixed."""
    return urllib.parse.urlsplit(page).scheme == 'https' and not secure_context(url)


class Redirects(urllib.request.HTTPRedirectHandler):
    """Follows redirects as browsers do: a 308 like a 307 (urllib follows 308 only from Python 3.11 on), and never, for a
    request made for a page (request(page=...)), to a URL that page could not fetch: mixed() refuses the hop, as the
    browser does, and the request fails with that reason."""
    http_error_308 = urllib.request.HTTPRedirectHandler.http_error_302

    def redirect_request(self, req, fp, code, msg, headers, newurl):
        page = getattr(req, 'page', None)
        if page and mixed(page, newurl):
            raise urllib.error.URLError(f'redirected to {newurl}, which {page} cannot fetch (mixed content)')
        new = super().redirect_request(req, fp, 307 if code == 308 else code, msg, headers, newurl)
        if new is not None:
            new.page = page
            if req.get_method() == 'HEAD':
                new.method = 'HEAD'   # a browser's HEAD stays a HEAD across a redirect (urllib's would become a GET)
        return new


OPENER = urllib.request.build_opener(Redirects)


def fields(message):
    """The response's headers by lower-cased name. COOP, COEP and Access-Control-Allow-Origin, which the browser reads with
    Fetch's "get", keep every line of their name joined with ', ' in order, so one sent twice is judged as the list the
    browser sees (not a valid value); any other header keeps its last line, as before."""
    out = {}
    for k, v in message.items():
        k = k.lower()
        out[k] = f'{out[k]}, {v}' if k in out and k in JOINED else v
    return out


def request(url, method='GET', headers=None, read=True, final_url=False, page=None, timeout=30):
    """(status, headers as fields() gives them, body), and with final_url a fourth item: the URL that answered, after
    redirects. page: the page a subresource request is made for (mixed content is refused, on the first URL and every
    redirect, as that page's browser refuses it). read: True for the whole body, False for none, a byte count to read at most
    (so a host that answers a range with the whole file costs no more than that), or a function of the status that
    returns one of those, called once the status has arrived. A request that fails sets headers[ERROR] to the reason: with
    status 0 when no response arrived, with the response's status and headers when its body was cut short (the
    connection dropped before Content-Length)."""
    try:
        req = urllib.request.Request(url, method=method, headers=headers or {})
        req.page = page   # a subresource request made for this page: mixed content is refused on every hop
        if page and mixed(page, url):
            raise urllib.error.URLError(f'{page} cannot fetch {url} (mixed content)')
        with OPENER.open(req, timeout=timeout) as r:
            h = fields(r.headers)
            body = b''
            count = read(r.status) if callable(read) else read
            try:
                if method == 'HEAD' or count is False:
                    pass
                elif count is True:
                    body = r.read()
                else:
                    while len(body) < count:   # until the count or the end of the body
                        chunk = r.read(count - len(body))
                        if not chunk:
                            break
                        body += chunk
                    if len(body) < count and r.length:   # the body ended before its Content-Length
                        raise http.client.IncompleteRead(body, r.length)
            except (http.client.HTTPException, OSError) as e:
                h[ERROR] = f'{type(e).__name__}: {e}'
            out = r.status, h, body, r.geturl()
    except urllib.error.HTTPError as e:
        out = e.code, fields(e.headers), b'', e.geturl() or url
    except Exception as e:   # no host answer and no listing value stops the report: the request fails with its reason
        out = 0, {ERROR: f'{type(e).__name__}: {getattr(e, "reason", e)}'}, b'', url
    return out if final_url else out[:3]


def isolated(h):
    return h.get('cross-origin-opener-policy', '').strip() == 'same-origin' and \
        h.get('cross-origin-embedder-policy', '').strip() in ('require-corp', 'credentialless')


def ascii_host(host):
    """A host name as the browser writes it: lower-cased, a name spelled in Unicode in its ASCII (punycode, IDNA) form.
    Raises UnicodeError for a name that has none."""
    host = host.lower()
    return host if host.isascii() else host.encode('idna').decode('ascii')


def origin(url):
    """scheme://host[:port], lower-cased, without the scheme's default port, as the browser serializes an origin: a host
    spelled in Unicode becomes its ASCII (punycode) form (ascii_host()), so it can also be sent as an Origin header."""
    p = urllib.parse.urlsplit(url)
    host = (p.hostname or '').lower()
    try:
        host = ascii_host(host)
    except UnicodeError:
        pass
    host = f'[{host}]' if ':' in host else host
    try:
        port = p.port
    except ValueError:   # a port that is not a number from 0 to 65535: the browser rejects the URL, so it has no origin
        return f'(no origin: invalid port) {url}'
    port = '' if port in (None, {'http': 80, 'https': 443}.get(p.scheme)) else f':{port}'
    return f'{p.scheme}://{host}{port}'


def secure_context(url):
    """Cross-origin isolation and service workers need a secure context: https, or http from a loopback host."""
    p = urllib.parse.urlsplit(url)
    host = (p.hostname or '').lower()
    if p.scheme == 'https':
        return True
    if p.scheme != 'http':
        return False
    if host == 'localhost' or host.endswith('.localhost'):
        return True
    try:
        return ipaddress.ip_address(host).is_loopback
    except ValueError:
        return False


# The part urls webdoctor checks: a relative path of plain segments (letters, digits, '_', '~', '-' and dots after the
# first character), joined by single slashes. The stage folder ends in a slash, so the stage folder + that path is exactly
# what new URL(part.url, scope).href gives in the page's data cache: no dot segment, escape, query, fragment or host to resolve
PART_PATH = r'[A-Za-z0-9_~-][A-Za-z0-9._~-]*(?:/[A-Za-z0-9_~-][A-Za-z0-9._~-]*)*'


def part_url(base, part):
    """(the URL the data cache fetches for a part, '') or (None, why). sw.js fetchWhole() fetches
    new URL(part.url, scope).href + '?v=' + part.sha1; webdoctor reproduces it only for a url of plain segments and a
    40-hex sha1, where it is provably the same URL, and names any other part instead of approximating the browser's URL
    parser."""
    url, sha1 = part.get('url'), part.get('sha1')
    if not (isinstance(sha1, str) and re.fullmatch(r'[0-9A-Fa-f]{40}', sha1)):
        return None, 'its sha1 is not 40 hex digits'
    if not (isinstance(url, str) and re.fullmatch(PART_PATH, url)):
        return None, "its url is not a plain relative path (segments of letters, digits, '.', '_', '~', '-')"
    return base + url + '?v=' + sha1, ''


# What webdoctor offers on a request it hashes or tests the body of (the game script, a whole .wasm part, the whole .wasm):
# only the codings the stdlib decodes, so every Python reads the same bytes. A host that serves a precompressed sibling
# (<file>.br) to a request offering br sends the plain file here; that sibling is judged by br_copy() instead
OFFERED_ENCODINGS = 'gzip, deflate'


def gunzip(data, limit=None):
    """(the bytes, n): a gzip body as browsers decode it, its first member only, and n, how many bytes follow that member.
    Chromium (net/filter/gzip_source_stream.cc) and Firefox (nsHTTPCompressConv.cpp) stop at the end of the first
    member and drop every byte after it without an error, so a body of several members (bgzip, or cat a.gz b.gz) hands
    the page the first member alone; Safari's decoder is closed source and was not checked. The bytes after the first
    member are never decoded. limit: at most limit + 1 bytes of output (a longer body shows as limit + 1, n 0). Raises
    zlib.error for a member cut short."""
    d = zlib.decompressobj(31)
    out = d.decompress(data, 0 if limit is None else limit + 1)
    if limit is not None and len(out) > limit:
        return out, 0   # at the cap: a longer body
    out += d.flush()
    if not d.eof:
        raise zlib.error('the stream ends early')
    return out, len(d.unused_data)


def coded_bound(limit):
    """How many coded bytes webdoctor reads for a body of at most limit bytes: the bytes on the wire of a part read whole,
    and each Content-Encoding layer before the last. Twice limit + 1 and 1 MiB is far above any coding's overhead (deflate
    grows incompressible data by about 0.1 % and a few bytes, gzip adds 18 bytes a member), so a coded stream of a body
    within the cap is never cut, while a decompression bomb stops at the bound."""
    return 2 * (limit + 1) + (1 << 20)


# decode_body()'s outcomes besides a decoded body ('')
NOT_OFFERED = 'not offered'   # a coding webdoctor did not offer and does not decode: noted, never failed
UNDECODABLE = 'does not decode'   # the body does not decode under its stated codings: the browser fails it too
BOUND = 'bound'   # an earlier layer is longer than coded_bound(limit): webdoctor stops there, as at the wire's bound
# a gzip body with bytes after its first member (another member, e.g. bgzip or cat a.gz b.gz): decoded as browsers decode
# it, the first member alone, which the caller judges (UE-413193): a listed size or sha1 judges it by itself, and where none
# is listed the body fails, because nothing shows that the first member is the whole file
EXTRA = 'bytes after the first gzip member'


def extra_note(why, judged):
    """decode_body()'s EXTRA text for a check's detail: judged, a listed size or sha1 the first member's bytes passed, which
    makes it a note (Chromium and Firefox hand the page those bytes); else the reason a check fails."""
    return why + ('; a note only: the listed size or sha1 matches the first member, which Chromium and Firefox hand the page '
                  '(Safari\'s decoder was not checked); re-compress the file as one member' if judged else
                  '; no listed size or sha1 judges it, so webdoctor cannot show that the first member is the whole file: '
                  're-compress the file as one member')


def decode_body(body, h, limit=None):
    """(the bytes the browser hands the page, '', '') after HTTP Content-Encoding decoding, as fetch() and a script load
    decode them: gzip (its first member only, gunzip()) and deflate (zlib, or raw as browsers also take it), each coding in
    order. A gzip layer with bytes after its first member gives (those bytes, why, EXTRA), why naming how many bytes
    browsers drop there, for the caller to judge (extra_note()).
    limit: decode at most limit + 1 bytes of the body, the last layer decoded (a longer body shows as limit + 1); each
    earlier layer, the next layer's coded stream, at most coded_bound(limit) bytes. Else (None, why, kind): NOT_OFFERED for
    a coding webdoctor did not offer ('contents not hashed (served with Content-Encoding: <coding>, not offered)'): browsers
    offer br and zstd too, so the page reads it, and it is noted, never failed; UNDECODABLE ('does not decode as
    Content-Encoding: <coding> (<error>)') for a body that does not decode under its stated coding, which the browser fails
    too; BOUND for an earlier layer longer than coded_bound(limit), which the caller judges as it judges the bytes on the
    wire past that bound: a read stopped there, the body longer than it may be."""
    stated = h.get('content-encoding', '')
    codings = [c.strip().lower() for c in stated.split(',') if c.strip() and c.strip().lower() != 'identity']
    if any(c not in ('gzip', 'x-gzip', 'deflate') for c in codings):
        return None, f'contents not hashed (served with Content-Encoding: {stated}, not offered)', NOT_OFFERED
    data = body
    layers = list(reversed(codings))
    dropped = []   # bytes after the first member of a gzip layer, which browsers drop
    try:
        for k, c in enumerate(layers):
            # only the last layer decoded is the body and takes its cap; an earlier one is the next layer's coded stream, which
            # can be longer than the body it decodes to (incompressible data and each coding's framing), so it takes coded_bound()
            cap = limit if limit is None or k == len(layers) - 1 else coded_bound(limit)
            if c != 'deflate':   # gzip: its first member only, as browsers decode it
                out, extra = gunzip(data, cap)
                if extra:
                    where = f' (Content-Encoding {stated}, layer {k + 1} of {len(layers)} decoded)' if len(layers) > 1 else ''
                    dropped.append(f'{extra} coded bytes follow the first gzip member{where}, and Chromium and Firefox drop them')
            else:
                tries = (15, -15)
                for n, wbits in enumerate(tries):
                    try:
                        d = zlib.decompressobj(wbits)
                        out = d.decompress(data, (cap + 1) if cap is not None else 0)
                        if cap is None or len(out) <= cap:   # read to its end: a stream cut short does not decode
                            out += d.flush()
                            if not d.eof:
                                raise zlib.error('the stream ends early')
                        break
                    except zlib.error:
                        if n == len(tries) - 1:
                            raise
            if k < len(layers) - 1 and cap is not None and len(out) > cap:
                return None, (f"its coded stream is longer than webdoctor's bound ({cap} bytes: Content-Encoding {stated}, "
                              f"layer {k + 1} of {len(layers)} decoded, {c})"), BOUND
            data = out
        if limit is not None:
            data = data[:limit + 1]
    except Exception as e:
        return None, f'does not decode as Content-Encoding: {stated} ({type(e).__name__})', UNDECODABLE
    if dropped:
        return data, '; '.join(dropped), EXTRA
    return data, '', ''


def cors_refused(final, h, page_origin):
    """'' when the page's CORS fetch() may read a response whose final URL is final (fix 4's rule: on the page's origin,
    or Access-Control-Allow-Origin * or the page's origin), else why not."""
    acao = h.get('access-control-allow-origin', '').strip()
    if origin(final) == page_origin or acao in ('*', page_origin):
        return ''
    return f'{final} is on another origin without Access-Control-Allow-Origin for the page ({acao or "none"}), so the page\'s fetch() cannot read it'


def sha1_of(entry):
    """The entry's sha1 as the data cache compares it: a string of 40 hex digits, either case (fill()'s hasher gate and
    differs() for a code file, sha1Of() for a container), lower-cased, or None. A value those convert with String()
    first, such as a list of one 40-hex string, is not read (no list UAT writes holds one)."""
    sha1 = entry.get('sha1')
    return sha1.lower() if isinstance(sha1, str) and re.fullmatch(r'[0-9A-Fa-f]{40}', sha1) else None


def truthy(value):
    """A JSON value as JavaScript's if (value) reads it: null, false, 0 and '' are false; any object or array, an empty
    one included, is true."""
    if value is None or isinstance(value, bool):
        return bool(value)
    if isinstance(value, (int, float)):
        return value != 0 and value == value
    if isinstance(value, str):
        return value != ''
    return True


def count(value):
    """value as a byte count (an int), or None: a whole number of 0 or more, a JSON float with no fractional part (10244.0)
    included, as JavaScript compares a number; a bool, a fraction or anything else is no size."""
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        return None
    if isinstance(value, float) and not value.is_integer():
        return None
    return int(value) if value >= 0 else None


def listed_size(entry):
    """(the entry's size, '') when the data cache compares one, (None, '') when it compares none, (None, why) when it
    compares one no file can have. sw.js fill(): entry.size && blob.size !== entry.size, so a size that is not set (0,
    null, false, '') is not compared and any other must be a byte count (a whole JSON float included)."""
    value = entry.get('size')
    if not truthy(value):
        return None, ''
    n = count(value)
    return (n, '') if n else (None, f'size {json.dumps(value)} is not a byte count, so no file matches it')


def indexed(entry):
    """Does the data cache serve this entry? sw.js indexManifest() keeps an entry only when e.url && e.sha1; any other
    is read at its own URL from the host."""
    return truthy(entry.get('url')) and truthy(entry.get('sha1'))


def split(entry):
    """Is the entry listed with parts? sw.js fetchWhole() takes any parts that are set (if (!entry.parts) ...) as them."""
    return truthy(entry.get('parts'))


def read_listing(value):
    """(the entries of a decoded list, ['entry <i>: <json>' for each one the page cannot read]). The page reads every
    entry's fields (wasm-loader.js: f.parts, f.url.startsWith), so an entry that is not an object with a string url fails
    it; such an entry is named and left out of every other check. A value that is not a list gives no entries."""
    if not isinstance(value, list):
        return [], []
    kept, dropped = [], []
    for i, e in enumerate(value):
        if isinstance(e, dict) and isinstance(e.get('url'), str):
            kept.append(e)
        else:
            dropped.append(f'entry {i}: {json.dumps(e)[:80]}')
    return kept, dropped


def decode_list(status, body):
    """A JSON file as the page's Response.json() reads it: UTF-8 (bad bytes replaced), one leading BOM dropped, and no
    NaN or Infinity (JSON.parse rejects them); None for an answer other than 200 or a body that is not JSON."""
    def refuse(name):
        raise ValueError(f'{name} is not JSON')
    try:
        return json.loads(body.decode('utf-8-sig', 'replace'), parse_constant=refuse) if status == 200 else None
    except Exception:
        return None


def page_metas(page):
    """The page's ue-* metas, {name: content} of the first <meta> of each name, as the page's pageMeta() reads them
    (document.querySelector), and '' or the parser's error. A browser never fails a parse, so on an error the metas
    read before it still count."""
    class Meta(html.parser.HTMLParser):
        def __init__(self):
            super().__init__()
            self.found = {}

        def handle_starttag(self, tag, attrs):
            a = dict(attrs)
            name = a.get('name') or ''
            if tag == 'meta' and name.startswith('ue-') and name not in self.found:
                self.found[name] = a.get('content') or ''
    p = Meta()
    try:
        p.feed(page.decode('utf-8', 'replace'))
        p.close()
    except Exception as e:   # html.parser raises on some malformed markup
        return p.found, f'{type(e).__name__}: {e}'
    return p.found, ''


def page_base_href(page):
    """The href of the page's first <base> with one ('' without), which the page's relative fetches resolve against
    (document.baseURI): fetch('wasm-cache.json') and the service worker's script URL."""
    class Base(html.parser.HTMLParser):
        def __init__(self):
            super().__init__()
            self.href = None

        def handle_starttag(self, tag, attrs):
            a = dict(attrs)
            if tag == 'base' and self.href is None and a.get('href'):
                self.href = a['href']
    p = Base()
    try:
        p.feed(page.decode('utf-8', 'replace'))
        p.close()
    except Exception:   # html.parser raises on some malformed markup; a base read before it still counts
        pass
    return p.href or ''


def folder_of(url):
    """The URL as a folder: its path ending in '/', without query or fragment."""
    p = urllib.parse.urlsplit(url)
    return urllib.parse.urlunsplit((p.scheme, p.netloc, p.path.rstrip('/') + '/', '', ''))


def anchor_of(url):
    """The folder a URL whose page failed is taken as: the URL itself as a folder (folder_of()), except a last path segment
    with a dot in it (index.html, game.html, a file URL given directly), whose folder is the one it is in."""
    p = urllib.parse.urlsplit(url)
    last = p.path.rsplit('/', 1)[-1]
    return urllib.parse.urljoin(urllib.parse.urlunsplit((p.scheme, p.netloc, p.path or '/', '', '')), '.') if '.' in last else folder_of(url)


def doctor(url, hash_containers=False):
    """The report for the stage players open at url. hash_containers: read a split container's parts whole and hash them
    against its sha1, as the .wasm's parts are (downloads the whole container); else 2-byte ranges, its part contents not
    hashed."""
    out = []

    def add(ok, what, detail, response):
        """One check on response = (status, headers, the statuses its request asks for), None for a check made from no
        request. A request that failed, was cut short or answered another status fails every check made from it, with the
        reason, so no check passes on an answer it does not judge."""
        if response:
            s, h, expect = response
            if ERROR in h:
                ok, detail = False, f'{detail}; the request failed: {h[ERROR]}'
            elif s not in expect:
                ok, detail = False, f'{detail}; answered {s}, not {" or ".join(map(str, expect))}'
        out.append({'pass': bool(ok), 'check': what, 'detail': detail})

    def is_page(s, h):
        return s == 200 and ERROR not in h and h.get('content-type', '').split(';')[0].strip().lower() == 'text/html'

    # The page is the URL players open, as given (its query included: page arguments such as ?sw=0 change what the page
    # does), after redirects as browsers follow them. Every later URL is taken in one anchor: the folder the page's final
    # URL resolves its relative URLs against (new URL('wasm-cache.json', location.href)), or the given URL as a folder when
    # the page check fails. The isolation verdict, the Cache-Control check and the .wasm's origin check judge this page
    given = urllib.parse.urldefrag(url)[0]
    s, h, page, page_url = request(given, final_url=True)
    r = (s, h, (200,))
    page_ok = is_page(s, h)
    base_href = page_base_href(page) if page_ok and s == 200 else ''
    base = urllib.parse.urljoin(urllib.parse.urljoin(page_url, base_href), '.') if page_ok else anchor_of(given)
    scope_path = urllib.parse.urlsplit(base).path or '/'
    page_split = urllib.parse.urlsplit(page_url)
    page_path = page_split.path or '/'
    page_query = dict(reversed(urllib.parse.parse_qsl(page_split.query, keep_blank_values=True)))   # the first of a name, as URLSearchParams.get()
    moved = f' (redirected to {page_url})' if page_url != given else ''
    add(h.get('content-type', '').lower().startswith('text/html'), 'the page players open is served as text/html',
        f'{given}{moved}: {s} {h.get("content-type")}', r)
    metas, error = page_metas(page) if s == 200 else ({}, '')
    # <anchor>index.html is the same page: 200 HTML with the same first ue-* metas (a page built per request differs byte
    # for byte, so its bytes are not compared). sw.js isolates the anchor and <anchor>index.html alike (isGamePage()), and
    # players reach the stage at either
    index_url = base + 'index.html'
    if page_ok and page_url == index_url:
        idx_s, idx_h, idx_metas, idx_final = s, h, metas, page_url
    else:
        idx_s, idx_h, idx_body, idx_final = request(index_url, final_url=True)
        idx_metas = page_metas(idx_body)[0] if is_page(idx_s, idx_h) else {}
    same = page_ok and is_page(idx_s, idx_h) and idx_metas == metas
    idx_detail = (f'{index_url}' + (f' (redirected to {idx_final})' if idx_final != index_url else '') +
                  f': {idx_s or idx_h.get(ERROR)} {idx_h.get("content-type")}')
    if not page_ok:
        idx_detail += f'; the page players open ({given}) is not a 200 HTML page, so the stage is taken at {base}'
    elif not same and is_page(idx_s, idx_h):
        differ = sorted(k for k in set(metas) | set(idx_metas) if metas.get(k) != idx_metas.get(k))
        idx_detail += '; ue-* metas differ: ' + ', '.join(f'{k}={metas.get(k)!r} vs {idx_metas.get(k)!r}' for k in differ[:5])
    if same and urllib.parse.urljoin(idx_final, '.') != base:
        idx_detail += f'; note: it resolves its relative URLs against {urllib.parse.urljoin(idx_final, ".")}, not {base}'
    last = page_path.rsplit('/', 1)[-1]
    if page_ok and last and '.' not in last:
        # a folder URL that lost its slash, served without a redirect, cannot be told from an extensionless page name
        idx_detail += (f'; {page_url} has no trailing slash, so the page resolves its files against {base}: if {last} is the '
                       f'stage folder, give players {folder_of(page_url)} (or have the host redirect to it)')
    add(same, '<folder>index.html serves the same page as the URL players open (200 HTML, the same ue-* metas)', idx_detail, None)
    page_coep = h.get('cross-origin-embedder-policy', '').strip() if isolated(h) else 'require-corp'
    # A page with this meta registers sw.js?isolate=1 (wasm-loader.js swUrl())
    meta = metas.get('ue-sw-isolation') == '1'
    unreadable = f'; its HTML cannot be read past a point ({error})' if error and 'ue-sw-isolation' not in metas else ''
    sw_url = base + ('sw.js?isolate=1' if meta else 'sw.js')
    sw_s, sw_h, _, sw_final = request(sw_url, final_url=True)
    # The browser fetches a service worker script with redirect mode "error": a redirect fails its registration
    sw_moved = sw_final != sw_url
    sw_js = sw_s == 200 and ERROR not in sw_h and sw_h.get('content-type', '').split(';')[0].strip() in JS_TYPES and not sw_moved
    # wasm-loader.js (files = await (await fetch('wasm-cache.json', ...)).json()) and sw.js manifest() fetch() the list: a final
    # URL on another origin needs CORS for the page, else the page reads no list
    list_s, list_h, body, list_final = request(base + 'wasm-cache.json', page=page_url, headers={'Origin': origin(page_url)}, final_url=True)
    list_cors = cors_refused(list_final, list_h, origin(page_url)) if list_s == 200 else ''
    files = decode_list(list_s, body) if not list_cors else None
    # Cross-origin isolation needs a secure context and COOP/COEP on the page, from the host or from the service worker
    # route: with ue-sw-isolation 1 the page registers sw.js?isolate=1, which adds COOP and COEP to the game page's
    # navigation (<base> and <base>index.html, sw.js isGamePage()) and its Worker scripts (sw.js isolated()), and reloads
    # once. The worker cannot register a script that redirects or is not JavaScript, wasm-cache.json {"sw": "off"}
    # stops the page from registering it (swKilled()), a page opened with ?sw=0 registers none (wasm-loader.js), and the
    # worker, whose scope is the anchor, isolates no page at another path (isGamePage())
    why_not = ''
    if meta and not isolated(h):
        why_not = ('the page is opened with ?sw=0, so it registers no service worker' if page_query.get('sw') == '0' else
                   f'the service worker isolates only {base} and {base}index.html (sw.js isGamePage()), not {page_url}'
                   if page_path not in (scope_path, scope_path + 'index.html') else
                   f'sw.js?isolate=1 redirects to {sw_final} (a service worker script cannot)' if sw_moved else
                   'sw.js?isolate=1 is not served as JavaScript' if not sw_js else
                   'wasm-cache.json is {"sw": "off"}, which keeps the service worker off' if isinstance(files, dict) and files.get('sw') == 'off' else '')
    secure = secure_context(page_url)
    detail = f'COOP={h.get("cross-origin-opener-policy")} COEP={h.get("cross-origin-embedder-policy")}' + unreadable
    if not secure:
        detail += f'; not a secure context (https, or http from localhost or a loopback address): {page_url}'
    elif not isolated(h):
        sent = 'cross-origin-opener-policy' in h or 'cross-origin-embedder-policy' in h
        detail += ('; ue-sw-isolation 1: the service worker adds them (a top-level page, after one reload)' if meta and not why_not else
                   f'; ue-sw-isolation 1, but {why_not}' if meta else
                   '; a host that cannot send them: bInjectIsolationHeaders (ue-sw-isolation 1)' if s == 200 and not sent and not unreadable else '')
    add(secure and (isolated(h) or (meta and not why_not)), 'the page is cross-origin isolated (COOP same-origin, COEP require-corp)', detail, r)
    add('immutable' not in h.get('cache-control', ''), 'the page is not cached as immutable (a new deploy must be seen)', h.get('cache-control', ''), r)
    add(sw_js, 'sw.js is served as JavaScript, without a redirect', f'{sw_url}: {sw_s} {sw_h.get("content-type")}' +
        (f'; redirects to {sw_final} (a service worker script cannot)' if sw_moved else ''), (sw_s, sw_h, (200,)))
    off = isinstance(files, dict) and files.get('sw') == 'off'
    cache_list = isinstance(files, list)
    files, dropped = read_listing(files)
    add(bool(files) or off, 'wasm-cache.json lists the files (or is the kill switch {"sw": "off"})',
        f'{list_s}, ' + ('{"sw": "off"}: the data cache is off, the probes read wasm-manifest.json' if off else f'{len(files)} entries') +
        (f'; {list_cors}' if list_cors else ''), (list_s, list_h, (200,)))
    if dropped:
        add(False, 'every wasm-cache.json entry is an object with a string url (the page reads each entry\'s fields)',
            '; '.join(dropped[:5]) + (f'; {len(dropped)} in all' if len(dropped) > 5 else ''), None)
    unmatched = [f'{f["url"]}: {why}' for f in files if indexed(f) for why in (listed_size(f)[1],) if why]
    if unmatched:
        add(False, 'every size the data cache compares is a byte count (sw.js refuses a code file listed with a 40-hex sha1 whose size is not its listed one, and does not store a data file of another size)',
            '; '.join(unmatched[:5]) + (f'; {len(unmatched)} in all' if len(unmatched) > 5 else ''), None)
    # The page reads wasm-manifest.json, the files the engine mounts (url, size, late; check_stage.py checks that both lists
    # agree), first on every load and stops without it. The files the engine reads from the host: with a list, the data
    # cache's; with the kill switch or no list the page runs without the data cache, and every engine read goes to the host
    # for the files of wasm-manifest.json
    man_s, man_h, man_body, man_final = request(base + 'wasm-manifest.json', page=page_url, headers={'Origin': origin(page_url)}, final_url=True)
    man_cors = cors_refused(man_final, man_h, origin(page_url)) if man_s == 200 else ''
    manifest, man_dropped = read_listing(decode_list(man_s, man_body) if not man_cors else None)
    add(bool(manifest) and not man_dropped, 'wasm-manifest.json lists the files the engine mounts (the page stops without it)',
        f'{man_s}, {len(manifest)} entries' + (f'; not an object with a string url: {"; ".join(man_dropped[:5])}' if man_dropped else '') +
        (f'; {man_cors}' if man_cors else ''), (man_s, man_h, (200,)))
    engine_files = files if cache_list else manifest
    page_origin = origin(page_url)

    def br_copy(url, entry, name, plain):
        """A listed "br" is the staged .br sibling's size (check_stage.py); the page itself never compares it (sw.js and
        wasm-loader.js read it only for progress and the HTTP-cache estimate: sw.js wire = entry.br || entry.size,
        wasm-loader.js wire(f)). plain: the headers of the GET that offered only gzip and deflate. When that answer came
        back with no Content-Encoding, the host serves stored files, so browsers, which offer br, get its stored .br: a
        br answer of another length is a stale copy they get (the page refuses a code file listed with a 40-hex sha1
        whose bytes still differ once fetched again), and
        fails. When it came back coded, the host compresses on
        the fly and is right to send other bytes, so a mismatch is a note. Known limit: a host that compresses only with
        br on the fly and sends identity to gzip and deflate is judged as storing files."""
        listed_br = count(entry.get('br'))
        if not listed_br:
            return
        s, h, body = request(base + url, page=page_url, headers={'Accept-Encoding': 'br', 'Origin': page_origin}, read=listed_br + 1)
        if s != 200 or ERROR in h:
            return   # the GET above judged the file; this one only compares a sibling
        coded = h.get('content-encoding', '').strip().lower() == 'br'
        same = coded and len(body) == listed_br
        stored = plain.get('content-encoding', '').strip().lower() in ('', 'identity')
        got = f'{"more than " + str(listed_br) if len(body) > listed_br else len(body)} bytes'
        add(same or not coded or not stored, f'{name}\'s br copy matches the staged .br',
            (f'{url}: {listed_br} bytes, listed br {listed_br}' if same else
             f'{url}: not served br to a request offering it' if not coded else
             f'{url}: served br with {got}, listed br {listed_br}: a stale stored .br, which browsers get (they offer br); judged '
             'a stored copy because the GET offering gzip and deflate came back with no Content-Encoding; re-upload the .br '
             'files from the same build' if stored else
             f'{url}: served br with {got}, listed br {listed_br}; a note only: the GET offering gzip and deflate came back '
             f'{plain.get("content-encoding")}, so the host compresses on the fly and may send other bytes; if this host serves '
             'static .br files, re-upload them from the same build'), None)

    # The game script, named as wasm-loader.js names it: from the list it read (none with the kill switch: files = []), the
    # first entry under <ue-project>/Binaries/Wasm/ named <game>.js or <game>-Wasm-<Config>.js, else <game>.js there
    # (scriptUrl), where <game> is ue-game, else ue-project, a placeholder (%...%) not counting. The page then fetch()es it
    # (CORS) and runs it from that Blob when the script reads Module.mainScriptUrlOrBlob; otherwise, or when that fetch
    # fails, it runs it by URL (script.src = scriptUrl): a classic script, which needs a JavaScript type, and the engine's
    # pthread Workers (every web build links -pthread -sPROXY_TO_PTHREAD, WasmToolChain.cs) then start from that URL,
    # which a Worker loads only from the page's origin
    glue_wasm = None   # the .wasm the game script's glue asks for, once the script is read
    project = metas.get('ue-project') or ''
    game_meta = metas.get('ue-game') or ''
    game = game_meta if game_meta and not game_meta.startswith('%') else project
    what = 'the game script the page names loads the way the page loads it (wasm-loader.js scriptUrl)'
    listed_script = next((f for f in files if f['url'].startswith(project + '/Binaries/Wasm/') and
                          re.fullmatch(re.escape(game) + r'(?:-Wasm-[A-Za-z]+)?\.js', f['url'].split('/')[-1])), None) if project else None
    script = listed_script['url'] if listed_script else f'{project}/Binaries/Wasm/{game}.js'
    # without a listed script the page asks the host for each name (HEAD: <Game>.js, then -Wasm-Shipping, -Test, -DebugGame)
    # and keeps the first that answers 2xx; any answer but a 404 ends the search on <Game>.js (UE-412638)
    # (the page's fetch() is a CORS request: an answer from another origin without Access-Control-Allow-Origin for the page is a
    # failed fetch to it, which ends the search too)
    found, ended = bool(listed_script), ''
    if not listed_script and project and '%' not in project:
        for config in ('', 'Shipping', 'Test', 'DebugGame'):
            name = f'{project}/Binaries/Wasm/{game}' + (f'-Wasm-{config}' if config else '') + '.js'
            if not re.fullmatch(PART_PATH, name):
                break
            # (as the page asks: cache: 'no-cache', and an answer after 5 s ends its search)
            head_s, head_h, _, head_final = request(base + name, method='HEAD', page=page_url, read=False, final_url=True,
                                                    headers={'Origin': page_origin, 'Cache-Control': 'no-cache', 'Pragma': 'no-cache'},
                                                    timeout=5)
            if head_s and cors_refused(head_final, head_h, page_origin):
                head_s = 0
            if 200 <= head_s < 300:
                script, found = name, True
                break
            if head_s != 404:
                ended = f'{name}: {head_s or "no answer the page can read"}'
                break
    fallback = '' if found else (f' (the page\'s name when its list names no script: its HEAD search ended at {ended}, UE-412638)' if ended
                                 else ' (the page\'s name when its list names no script and the host has none of '
                                 '<Game>.js, <Game>-Wasm-Shipping.js, -Test.js or -DebugGame.js: UE-412638)')
    if not project or '%' in project:
        add(False, what, 'the page names no project (<meta name="ue-project">), so it stops before the game script', r)
    elif listed_script and split(listed_script):   # a script listed with parts is checked through them (through_parts)
        glue_wasm = f'{project}/Binaries/Wasm/' + script.split('/')[-1][:-3] + '.wasm'
    elif not re.fullmatch(PART_PATH, script):
        add(False, what, f'{script!r}: webdoctor checks only a script path of plain segments', None)
    else:
        js_s, js_h, js_body, js_final = request(base + script, page=page_url, final_url=True,
                                                headers={'Origin': page_origin, 'Accept-Encoding': OFFERED_ENCODINGS})
        js_type = js_h.get('content-type', '').split(';')[0].strip()
        # the bytes the page gets: fetch() and the script load decode its Content-Encoding (decode_body())
        js_data, js_coding, js_kind = decode_body(js_body, js_h) if js_s == 200 else (js_body, '', '')
        js_text, quote = (js_data or b'').decode('utf-8', 'replace'), "[\"']"   # the page's readsBlob test (none on bytes it cannot read)
        blob = bool(re.search(r'Module\[' + quote + r'mainScriptUrlOrBlob' + quote + r'\]|Module\.mainScriptUrlOrBlob\b', js_text)) and \
            not re.search(r'ignoredModuleProp\(' + quote + r'mainScriptUrlOrBlob' + quote + r'\)', js_text)
        cross = origin(js_final) != page_origin
        acao = js_h.get('access-control-allow-origin', '').strip()
        if js_kind == NOT_OFFERED:
            # a coding webdoctor did not offer (a host that sends br regardless; browsers offer it): its text cannot be read,
            # so the mainScriptUrlOrBlob test is skipped and the route judged from the headers: on the page's origin a route
            # is open either way; from another origin only the Blob route can work, which needs CORS
            ok = not cross or acao in ('*', page_origin)
            route = ('by a route judged from its headers only (the mainScriptUrlOrBlob test needs its decoded text)' if ok else
                     f'by neither route from {js_final}, another origin: the fetch() Blob route needs Access-Control-Allow-Origin * or '
                     f'the page\'s origin ({acao or "none"}), and by URL its pthread Workers cannot start from another origin')
        elif blob and (not cross or acao in ('*', page_origin)):
            ok, route = True, 'from its fetch() Blob (it reads Module.mainScriptUrlOrBlob)'
        elif cross:
            ok, route = False, (f'by URL from {js_final}, another origin: the engine\'s pthread Workers start from that URL (-pthread '
                                '-sPROXY_TO_PTHREAD), and a Worker loads only its page\'s origin; only the fetch() Blob route works '
                                'there, which needs a script that reads Module.mainScriptUrlOrBlob (it ' + ('does' if blob else 'does not') +
                                f') and Access-Control-Allow-Origin * or the page\'s origin ({acao or "none"})')
        else:
            ok, route = js_type in JS_TYPES, 'by URL' + ('' if js_type in JS_TYPES else ', which needs a JavaScript type')
        bad_coding = js_kind == UNDECODABLE
        listed_sha1 = sha1_of(listed_script) if listed_script else None
        digest = hashlib.sha1(js_data).hexdigest() if listed_sha1 and js_s == 200 and ERROR not in js_h and js_data is not None else None
        # bytes after the first gzip member, which browsers drop: judged by the listed sha1 below when there is one; without
        # one nothing shows that the first member is the whole script, so the script fails (UE-413193)
        unjudged_extra = js_kind == EXTRA and digest is None
        extra_why = js_coding if js_kind == EXTRA else ''
        if js_kind == EXTRA and (digest is None or digest == listed_sha1):   # (a stale hash names the cause in its own check)
            js_coding = extra_note(js_coding, digest is not None)
        add(js_s == 200 and ok and not bad_coding and not unjudged_extra, what,
            f'{script}: {js_s} {js_h.get("content-type")} {len(js_body)} bytes' + fallback +
            (f'; loads {route}' if js_s == 200 and not bad_coding else '') + (f'; {js_coding}' if js_coding else ''), (js_s, js_h, (200,)))
        # A listed script read whole is hashed as the .wasm's parts are (the decoded bytes, a 40-hex sha1 only): the page
        # refuses a stale copy (wasm-loader.js bodyDiffers(); sw.js differs() for the data cache's): it fetches it once more
        # with cache: 'reload' and stops if it still differs. A script without such a sha1, or served with a coding
        # webdoctor does not decode, is not hashed (the script check says so)
        if digest is not None:
            add(digest == listed_sha1, 'the listed game script hashes to its sha1 (the page fetches a stale copy once more, then stops)',
                f'{script}: sha1 {digest}, listed {listed_sha1}' + (f'; {extra_why}' if extra_why and digest != listed_sha1 else ''), None)
        if listed_script and js_s == 200:
            br_copy(script, listed_script, 'the game script', js_h)
        # The .wasm the glue asks for: the Emscripten glue loads locateFile("<name>.wasm") (findWasmBinary()), which the
        # page maps to <ue-project>/Binaries/Wasm/<name> (wasm-loader.js locateFile); <name> is the linked output's, the
        # script's own name with .wasm, which a glue whose text cannot be read is taken to ask for. A script that does not
        # load stops the page before its glue asks for anything
        found = re.search(r'locateFile\(["\']([^"\'/]+\.wasm)["\']\)', js_text)
        if js_s == 200 and ERROR not in js_h and ok and not bad_coding:
            glue_wasm = f'{project}/Binaries/Wasm/' + (found[1] if found else script.split('/')[-1][:-3] + '.wasm')
    # The .wasm the page runs: the one the glue asks for (glue_wasm), as the list gives it when it lists that url, else at
    # its own URL (the kill switch, or a list without it); a page that stops before its script has none, and the first
    # listed .wasm is checked as before
    wasm = (next((f for f in files if f['url'] == glue_wasm), None) or {'url': glue_wasm}) if glue_wasm else \
        next((f for f in files if f['url'].endswith('.wasm')), None)
    # The container the Range probes read: the first listed one that holds a whole merged read (a Shipping stage lists a
    # 16-byte global.ucas first, too small to show a partial answer or a size-dependent one), else the largest. Only
    # entries with a size the probes can check count (a listed size by listed_size()), and not those listed with parts (a
    # file over a host's per-file limit, which the host serves only as its parts): .ucas files, else the Content/Paks files
    def usable(entries):
        return [dict(f, size=n) for f in entries for n in (listed_size(f)[0],) if n and not split(f)]
    ucas = [f for f in engine_files if f['url'].endswith('.ucas')]
    paks = [f for f in engine_files if '/Content/Paks/' in f['url']]
    probes = usable(ucas) or usable(paks)
    container = next((f for f in probes if f['size'] >= MERGED_BYTES), None) or max(probes, key=lambda f: f['size'], default=None)

    def through_parts(entry):
        """An entry over a host's per-file limit is listed with its parts and hosted only as them: the data cache fetches
        each part at new URL(part.url, scope) + '?v=' + part.sha1 (part_url()), in order, and joins their bodies (sw.js
        fetchWhole()); the entry's own URL is asked for only by the data cache's network fallback, which such a host cannot
        answer, so it is not checked. The data cache reads a part's url and sha1 only: a part's own size is compared when
        the listing gives one, and the joined length is judged against the entry's listed size, as sw.js fill() does. The
        .wasm's parts are read whole, each decoded to its listed size (at most the .wasm's listed size; for a part with no
        listed size, what the listed sizes before it leave) and one byte, and their joined bytes are hashed; a container's
        parts are read as a 2-byte range each, which shows each
        is there and gives its size (Content-Range, or a 200's Content-Length) without downloading the file, and are read
        and hashed as the .wasm's are with hash_containers"""
        whole = entry['url'].endswith('.wasm') or hash_containers
        name = 'the .wasm' if entry is wasm else entry['url']
        parts = entry['parts']
        why = ('the page is opened with ?sw=0, which runs it without the data cache that joins parts: the page stops '
               '(wasm-loader.js, a split file without the data cache)' if page_query.get('sw') == '0' else
               'its url or sha1 is not set, so the data cache does not serve it (sw.js indexManifest()) and the page asks the host '
               'for its own URL, which a host of its parts does not serve' if not indexed(entry) else
               f'its parts are {json.dumps(parts)[:40]}, not a non-empty list of parts' if not isinstance(parts, list) or not parts else
               f'it is listed over {DATA_CACHE_MAX_BYTES >> 30} GiB: the data cache never joins such a file (sw.js cacheable()) and '
               'reads it at its own URL' if (listed_size(entry)[0] or 0) > DATA_CACHE_MAX_BYTES else
               'it is listed late: the page stops on a late file in parts (wasm-loader.js splitLate)' if truthy(entry.get('late')) else '')
        if why:
            add(False, f'{name} is listed with parts the data cache can read', why, None)
            return
        listed = listed_size(entry)[0]
        problems, foreign, total, failed, digest, cut = [], [], 0, None, hashlib.sha1(), False
        planned = 0   # the listed sizes of the parts before this one (their read size when unlisted)
        unknown_from = None   # the first unlisted part whose decoded size is not known (a coding not offered)
        bad_codings, unjudged = [], []   # parts whose body does not decode; parts served with a coding webdoctor does not decode
        extras = []   # 'part <i>: <why>' for parts with bytes after their first gzip member, which browsers drop (UE-413193)
        extras_by_whole = []   # those of them with no listed size of their own: only the entry's size or sha1 judges their first member
        # what judges a part's first member: its own listed size, the entry's listed size (the sum) or its 40-hex sha1 (the hash)
        judged_whole = listed is not None or sha1_of(entry) is not None
        expect = (200,) if whole else (200, 206)
        for i, part in enumerate(parts):
            part = part if isinstance(part, dict) else {}
            purl, why = part_url(base, part)
            if purl is None:   # webdoctor checks only part urls it can build exactly as the page does
                problems.append(f'part {i}: {part.get("url")!r}: {why}; webdoctor checks only part urls of plain segments '
                                'with a 40-hex sha1')
                if failed is None:
                    failed = (0, {ERROR: f'part {i}: {part.get("url")!r} is not a part webdoctor can check'}, expect)
                continue
            psize = count(part.get('size'))
            if whole:   # read to its listed size and one byte, so a longer answer shows without reading all of it
                own = psize if psize is None or listed is None else min(psize, listed)
                # after an unlisted part whose decoded size is not known, an unlisted part may take up to the file's listed size
                left = listed if unknown_from is not None else None if listed is None else max(listed - planned, 0)
                caps = [own + 1] if own is not None else [left + 1] if left is not None else []
                cap = min(caps) if caps else True
                # the decoded output is capped at what the part may hold and one byte (a longer one fails by name); the bytes on
                # the wire are bounded generously, only to limit memory, so no coding's overhead fails a part of the right size
                wire = True if cap is True else coded_bound(cap - 1)
                s, h, body, final = request(purl, page=page_url, read=wire, final_url=True,
                                            headers={'Origin': page_origin, 'Accept-Encoding': OFFERED_ENCODINGS})
                wire_cut = wire is not True and len(body) >= wire
                data, coding, kind = decode_body(body, h, None if cap is True else cap - 1) if s == 200 and not wire_cut else (body, '', '')
                extra_why = coding if kind == EXTRA else ''
                # one outcome for a read stopped at coded_bound(), on the wire or in an earlier Content-Encoding layer: the part
                # is longer than it may be (more than its cap), and not read to its end
                stopped = wire_cut or kind == BOUND
                if wire_cut:
                    coding = f"its bytes on the wire are longer than webdoctor's bound ({wire} bytes)"
                got = cap if stopped else len(data) if data is not None else len(body)
                unsized = stopped or (cap is not True and data is not None and got >= cap)   # longer than it may be
                size_text = f'more than {cap - 1} bytes ({coding})' if stopped else f'more than {cap - 1} bytes' if unsized else f'{got} bytes'
                if kind == UNDECODABLE:
                    bad_codings.append(f'part {i}: {coding}')
                elif kind == NOT_OFFERED:
                    unjudged.append(f'part {i}: {coding}')
                elif not stopped:
                    digest.update(data)
            else:   # the first two bytes, and the part's size from the answer
                extra_why = ''
                s, h, body, final = request(purl, page=page_url, headers={'Range': 'bytes=0-1', **RANGE_HEADERS, 'Origin': page_origin},
                                            read=lambda status: 3 if status == 206 else False, final_url=True)
                m = re.fullmatch(r'bytes 0-(\d+)/(\d+)', h.get('content-range', '').strip())
                if s == 206 and m and int(m[2]) > 0 and int(m[1]) == min(2, int(m[2])) - 1 and len(body) == int(m[1]) + 1:
                    got = int(m[2])   # the total after the slash
                elif s == 200 and re.fullmatch(r'[0-9]+', h.get('content-length', '')):
                    got = int(h['content-length'])   # a host that ignores Range: its whole-file length, not read
                else:
                    got = None
                unsized = got is None
                size_text = (f'{got} bytes' if got is not None else
                             f'Content-Range={h.get("content-range")} {len(body)} bytes' if s == 206 else 'no Content-Length' if s == 200 else 'no size')
                got = got or 0
            cut |= unsized
            if failed is None and (ERROR in h or s not in expect):
                failed = (s, h, expect)
            total += got
            part_unknown = whole and any(u.startswith(f'part {i}:') for u in unjudged)   # a coding not offered: size unknown
            if psize is not None:
                planned += psize
            elif not part_unknown:
                planned += got
            elif unknown_from is None:
                unknown_from = i
            html = 200 <= s < 300 and h.get('content-type', '').split(';')[0].strip().lower() == 'text/html'
            # a range answer must not be compressed; a whole part is judged on its decoded bytes (decode_body())
            encoded = h.get('content-encoding') and not whole
            bad = whole and any(b.startswith(f'part {i}:') for b in bad_codings)
            sized = not (whole and any(u.startswith(f'part {i}:') for u in unjudged))
            if ERROR in h or s not in expect or html or unsized or bad or (sized and psize is not None and got != psize) or encoded:
                problems.append(f'part {i} {part.get("url")}: ' + ('missing (answered with an HTML page)' if html else f'{s} {size_text}') +
                                (f', listed {psize}' if psize is not None else '') +
                                (f' Content-Encoding={h["content-encoding"]}' if h.get('content-encoding') else '') +
                                (f' ({h[ERROR]})' if ERROR in h else '') + (' (its body does not decode)' if bad else '') +
                                (f' ({extra_why})' if extra_why else ''))
            elif extra_why and psize is None and not judged_whole:   # nothing judges the first member: it fails by itself
                problems.append(f'part {i} {part.get("url")}: {extra_note(extra_why, False)}')
            if extra_why:
                extras.append(f'part {i}: {extra_why}')
                if psize is None:
                    extras_by_whole.append(f'part {i}: {extra_why}')
            acao = h.get('access-control-allow-origin', '').strip()
            if origin(final) != page_origin and acao not in ('*', page_origin):
                foreign.append(f'part {i}: {final}: ' + ('an invalid port, so no origin' if origin(final).startswith('(no origin') else
                                                          f'Access-Control-Allow-Origin={h.get("access-control-allow-origin")}'))
        # a part that failed or answered another status fails every check made from the parts, with the reason
        parts_check = len(out)   # (its detail takes the note on parts with bytes after their first gzip member, below)
        add(not problems, f'{name}\'s parts answer ' + ('200' if whole else 'a 2-byte range') + ' (the data cache fetches and joins them)',
            '; '.join(problems) or f'{len(parts)} parts, {total} bytes' +
            ('' if whole else '; part contents not hashed (--hash-containers reads and hashes them)') +
            ''.join(f'; {u}' for u in unjudged) +
            (f'; the caps of unlisted parts after part {unknown_from} are the file\'s listed size (its decoded size is not known)'
             if unknown_from is not None and any(count(p.get('size')) is None for p in parts[unknown_from + 1:] if isinstance(p, dict)) else ''),
            failed)
        add(not foreign, f'{name}\'s parts are on the page\'s origin, or allow the page (CORS)', '; '.join(foreign) or 'same origin', failed)
        size_text = f'at least {total} bytes (a part was not read to its end)' if cut else f'{total} bytes'
        if unjudged:   # a part served with a coding webdoctor does not decode: its decoded length is not known
            # nor the sum or the hash, so nothing judges the first member of a part with bytes after it: it fails by itself
            add(not cut and not extras_by_whole, f'{name}\'s parts add up to its listed size',
                f'not judged: {"; ".join(unjudged)}' + (f'; {size_text}' if cut else '') +
                ''.join(f'; {extra_note(x, False)}' for x in extras_by_whole), failed)
        else:
            summed = not cut and (listed is None or total == listed)
            add(summed, f'{name}\'s parts add up to its listed size',
                (f'{size_text}, listed {listed}' if listed is not None else f'{size_text}, no size listed') +
                ''.join(f'; {x}' for x in extras if not summed), failed)
        # sw.js hashes a code file's joined parts as they arrive (fill()'s hasher gate, a 40-hex sha1 only) and refuses one
        # that differs (differs(): fetched once more, and the page stops if it still differs); a container's are hashed
        # when stored (sha1Of()), and one that differs is not stored. Judged
        # when every part answered and was read to its end; otherwise the checks above fail with the reason
        if whole and failed is None and not cut and not unjudged and not bad_codings:
            sha1 = sha1_of(entry)
            digest = digest.hexdigest()
            add(sha1 is None or digest == sha1, f'{name}\'s joined parts hash to its sha1 (as the data cache hashes them)',
                ('not compared: its sha1 is not 40 hex digits, and the data cache does not compare it either' if sha1 is None else
                 f'sha1 {digest}, listed {sha1}') + ''.join(f'; {x}' for x in extras if sha1 is not None and digest != sha1), None)
        # every check on the parts passed although a part has bytes after its first gzip member: the listing matches the first
        # members, which Chromium and Firefox hand the page, so a note on the parts check
        if extras and all(c['pass'] for c in out[parts_check:]):
            out[parts_check]['detail'] += '; ' + extra_note('; '.join(extras), True)

    if wasm and split(wasm):
        through_parts(wasm)
    elif wasm:
        s, h, body, wasm_url = request(base + wasm['url'], page=page_url, headers={'Accept-Encoding': OFFERED_ENCODINGS, 'Origin': page_origin},
                                       read=True, final_url=True)
        r = (s, h, (200,))
        add(h.get('content-type', '').split(';')[0].strip() == 'application/wasm', 'the .wasm is served as application/wasm', f'{s} {h.get("content-type")}', r)
        # The page fetches the .wasm with CORS (wasm-loader.js, the Emscripten loader: fetch(url, {credentials:
        # 'same-origin'})): on the page's origin that needs nothing more, under COEP too; a .wasm that ends on another origin
        # (a redirect to a CDN) needs Access-Control-Allow-Origin for the page: one value, * (no credentials go to another
        # origin) or the page's origin. CORP does not let a CORS fetch through
        same = origin(wasm_url) == page_origin
        acao = h.get('access-control-allow-origin', '').strip()
        add(same or acao in ('*', page_origin), 'the .wasm is on the page\'s origin, or allows the page (CORS)',
            'same origin' if same else f'{wasm_url}: Access-Control-Allow-Origin={h.get("access-control-allow-origin")}' +
            ('; it contains multiple values' if ',' in acao else ''), r)
        enc = h.get('content-encoding', '')
        data, coding, kind = decode_body(body, h) if s == 200 else (body, '', '')
        expect = listed_size(wasm)[0]
        bad = kind == UNDECODABLE
        # bytes after the first gzip member, which browsers drop: the listed size judges the first member; without one
        # nothing shows that it is the whole .wasm, so the GET fails (UE-413193)
        sized = data is not None and bool(expect) and len(data) == expect
        add(not bad and (data is None or not expect or len(data) == expect) and not (kind == EXTRA and not expect),
            f'the whole-file .wasm GET is complete ({enc or "identity"})',
            (f'{len(data)} bytes, expected {expect}' if data is not None else coding) + ('; contents not hashed' if data is not None else '') +
            (f'; {coding if expect and not sized else extra_note(coding, sized)}' if kind == EXTRA else ''), r)
        if s == 200:
            br_copy(wasm['url'], wasm, 'the .wasm', h)
    for entry in files:   # every other entry listed with parts, in listing order
        if entry is not wasm and split(entry):
            through_parts(entry)
    if (ucas or paks) and not container:
        add(False, 'a listed container can be read in ranges', 'no listed .ucas or Content/Paks file has a usable size (a byte count above 0, and not listed with parts), so the Range checks cannot run', None)
    if container:
        url = base + container['url']
        size = container['size']
        # Each answer is judged on the bytes that arrived and against the size the stage lists, the total after the slash
        # included (FirstFetch takes a container's size from it). A server ends a range at the file's last byte (RFC 9110,
        # 14.1.2), so a container under a probe's size answers all of itself
        # 1) FetchRanges' largest request, a merged 4 MiB read: 206 and that many bytes. Its body is read only on a 206, so
        # a host that ignores Range costs nothing here
        n = min(MERGED_BYTES, size)
        s, h, body = request(url, page=page_url, headers={'Range': f'bytes=0-{MERGED_BYTES - 1}', **RANGE_HEADERS}, read=lambda status: n + 1 if status == 206 else False)
        cr, enc = h.get('content-range', ''), h.get('content-encoding')
        add(cr.strip() == f'bytes 0-{n - 1}/{size}' and len(body) == n and not enc,
            'a 4 MiB Range read (the engine\'s merged reads) answers 206 with its range, its bytes and no compression',
            f'{container["url"]}: {s} Content-Range={cr} {len(body)} bytes Content-Encoding={enc}', (s, h, (206,)))
        # 2) one 256 KiB block, read to one byte more than the range: enough to see a longer answer, and a whole-file 200
        # costs no more than that
        n = min(BLOCK_BYTES, size)
        s, h, body = request(url, page=page_url, headers={'Range': f'bytes=0-{BLOCK_BYTES - 1}', **RANGE_HEADERS}, read=n + 1)
        r = (s, h, (206,))
        cr = h.get('content-range', '')
        add(s == 206, 'a Range read answers 206 (a 200 of the whole file needs the service worker everywhere)',
            f'{s}' + ('; the host ignores Range (a whole-file 200)' if s == 200 else ''), r)
        add(cr.strip() == f'bytes 0-{n - 1}/{size}' and len(body) == n, 'Content-Range and length match the range',
            f'{container["url"]}: {cr} {len(body)} bytes', r)
        add(not h.get('content-encoding'), 'the range is not compressed (compressed ranges break the engine\'s reads)', h.get('content-encoding', 'identity'), r)
        block = body if s == 206 and ERROR not in h and cr.strip() == f'bytes 0-{n - 1}/{size}' and len(body) == n and \
            not h.get('content-encoding') else None
        # 3) FirstFetch's size read of a .ucas
        s, h, body = request(url, page=page_url, headers={'Range': 'bytes=0-0', **RANGE_HEADERS}, read=2)
        cr = h.get('content-range', '')
        enc = h.get('content-encoding')
        add(cr.strip() == f'bytes 0-0/{size}' and len(body) == 1 and not enc, 'the size read (bytes=0-0) answers bytes 0-0/<listed size>',
            f'{s} {cr} {len(body)} bytes Content-Encoding={enc}', (s, h, (206,)))
        # 4) FetchRanges' reads start wherever an IoStore block starts: an unaligned range inside the container answers 206
        # with exactly that range, and its bytes are the file's bytes there: compared with the 256 KiB read from byte 0,
        # which covers them, when that read passed. A host that answers from byte 0 or from the wrong offset fails
        a = UNALIGNED_OFFSET if size > UNALIGNED_OFFSET + 1 else size // 2
        n = min(UNALIGNED_BYTES, size - a)
        s, h, body = request(url, page=page_url, headers={'Range': f'bytes={a}-{a + n - 1}', **RANGE_HEADERS},
                             read=lambda status: n + 1 if status == 206 else False)
        cr, enc = h.get('content-range', ''), h.get('content-encoding')
        judged = s == 206 and ERROR not in h and cr.strip() == f'bytes {a}-{a + n - 1}/{size}' and len(body) == n and not enc
        same = not judged or block is None or body == block[a:a + n]
        add(judged and same,
            'an unaligned Range read (the engine\'s IoStore reads start anywhere) answers 206 with its range and the file\'s bytes there',
            f'{container["url"]}: {s} Content-Range={cr} {len(body)} bytes Content-Encoding={enc}' +
            ('; bytes not compared (the 256 KiB read from byte 0 did not pass)' if judged and block is None else
             '' if same else f'; not the bytes at {a} (the 256 KiB read from byte 0 differs there)'), (s, h, (206,)))
        parts = urllib.parse.urlsplit(url)
        d, name = parts.path.rsplit('/', 1)
        double = urllib.parse.urlunsplit((parts.scheme, parts.netloc, d + '//' + name, '', ''))
        s, h, _ = request(double, page=page_url, headers={'Range': 'bytes=0-15', **RANGE_HEADERS}, read=False)
        add(s in (200, 206), 'a <dir>//<name> URL answers (the engine\'s fetch backend asks for it)', f'{s}', (s, h, (200, 206)))
    # 5) the fetch backend's first read of a file it serves (FirstFetch): two chunks from byte 0. On a file shorter than
    # that the range runs past its end, which a server answers with the file's bytes up to its end (RFC 9110, 14.1.2);
    # FirstFetch also takes a 200 of the whole file, and reads a 416 as an empty file. The body is read to the range and
    # one byte, whatever the status: a 200 of a longer file is judged on its length and those bytes
    fetched = [f for f in usable(paks) if not f['url'].endswith('.ucas')]
    chunk_of = lambda f: LATE_CHUNK_BYTES if f.get('late') is True else FETCH_CHUNK_BYTES
    first = next((f for f in fetched if f['size'] < 2 * chunk_of(f)), None) or next(iter(fetched), None)
    if first:
        url, size, chunk = base + first['url'], first['size'], chunk_of(first)
        n = min(2 * chunk, size)
        s, h, body = request(url, page=page_url, headers={'Range': f'bytes=0-{2 * chunk - 1}', **RANGE_HEADERS},
                             read=lambda status: n + 1 if status in (200, 206) else False)
        cr, enc = h.get('content-range', ''), h.get('content-encoding')
        whole = len(body) == size if size <= n else (len(body) == n + 1 and h.get('content-length') in (None, str(size)))
        good = not enc and ((s == 206 and cr.strip() == f'bytes 0-{n - 1}/{size}' and len(body) == n) or (s == 200 and whole))
        add(good, 'the fetch backend\'s first read (two chunks from byte 0, past the end of a shorter file) answers the file\'s start',
            f'{first["url"]}: bytes=0-{2 * chunk - 1}: {s} Content-Range={cr} {len(body)} bytes Content-Encoding={enc}' +
            ('; a 416 for a non-empty file: the engine would read it as empty' if s == 416 else ''), (s, h, (200, 206)))
    return {'base': base, 'page': page_url, 'checks': out, 'pass': all(c['pass'] for c in out)}


# ---- self-test: a correct and a broken local server -----------------------------------------------------------------------
def make_handler(root, good):
    class H(http.server.SimpleHTTPRequestHandler):
        def __init__(self, *a, **k):
            super().__init__(*a, directory=root, **k)

        def log_message(self, *a):
            pass

        def translate_path(self, path):
            return super().translate_path(path.replace('//', '/'))

        def guess_type(self, path):
            return 'application/wasm' if path.endswith('.wasm') else ('text/javascript' if path.endswith('.js') else super().guess_type(path))

        def end_headers(self):
            if good:
                self.send_header('Cross-Origin-Opener-Policy', 'same-origin')
                self.send_header('Cross-Origin-Embedder-Policy', 'require-corp')
                self.send_header('Cross-Origin-Resource-Policy', 'cross-origin')
                self.send_header('Cache-Control', 'no-cache')
            super().end_headers()

        def do_GET(self):
            rng = self.headers.get('Range')
            path = self.translate_path(self.path)
            if good and rng and os.path.isfile(path):
                a, z = rng.split('=')[1].split('-')
                data = open(path, 'rb').read()
                if int(a) >= len(data):   # RFC 9110: an unsatisfiable range
                    self.send_response(416)
                    self.send_header('Content-Range', f'bytes */{len(data)}')
                    self.send_header('Content-Length', '0')
                    self.end_headers()
                    return
                z = min(int(z), len(data) - 1) if z else len(data) - 1
                chunk = data[int(a):z + 1]
                self.send_response(206)
                self.send_header('Content-Range', f'bytes {a}-{z}/{len(data)}')
                self.send_header('Content-Length', str(len(chunk)))
                self.end_headers()
                self.wfile.write(chunk)
                return
            return super().do_GET()
    return H


def write_page(root):
    """A test stage's index.html naming project G (as UAT fills ue-project in) and its Development script G.js."""
    os.makedirs(os.path.join(root, 'G', 'Binaries', 'Wasm'), exist_ok=True)
    with open(os.path.join(root, 'index.html'), 'w') as f:
        f.write('<html><head><meta name="ue-project" content="G"></head></html>')
    with open(os.path.join(root, 'G', 'Binaries', 'Wasm', 'G.js'), 'w') as f:
        f.write('//')
    with open(os.path.join(root, 'G', 'Binaries', 'Wasm', 'G.wasm'), 'wb') as f:   # the .wasm its glue asks for
        f.write(bytes([0]) + b'asm' + bytes(4))


def write_lists(root, listing, manifest=None):
    """A test stage's wasm-cache.json (listing) and wasm-manifest.json: manifest, or the listing's engine files (not the
    game's .js and .wasm, not files listed with parts) when None, or none when False."""
    with open(os.path.join(root, 'wasm-cache.json'), 'w') as f:
        json.dump(listing, f)
    if manifest is None:
        manifest = [{k: v for k, v in e.items() if k in ('url', 'size', 'late')} for e in listing
                    if isinstance(e, dict) and isinstance(e.get('url'), str) and not e['url'].endswith(('.js', '.wasm')) and not e.get('parts')]
    if manifest is not False:
        with open(os.path.join(root, 'wasm-manifest.json'), 'w') as f:
            json.dump(manifest, f)


def serve(handler):
    """A local test host; stop() waits for its request threads, so no file of the folder is still open afterwards."""
    class Server(http.server.ThreadingHTTPServer):
        daemon_threads = False

        def handle_error(self, request, client_address):
            pass   # a probe that stops reading closes the connection while the host still writes

        def stop(self):
            self.shutdown()
            self.server_close()
    srv = Server(('127.0.0.1', 0), handler)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return srv


def range_probe_test():
    """The Range probes on a Shipping stage's layout (a 16-byte global.ucas listed before a large container) and on other
    layouts, on correct hosts (the self-test's, a chunked one and the engine's serve.py) and on hosts with the faults they
    must catch. Each case names every check that must fail."""
    ok = True

    def correct(root):
        return make_handler(root, True)

    def engine_server(root):
        sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'web'))
        try:
            import serve as engine
        finally:
            sys.path.pop(0)

        class E(engine.Handler):
            def __init__(self, *a, **k):
                super().__init__(*a, directory=root, **k)

            def log_message(self, *a):
                pass
        return E

    def compressing(threshold, only_when_asked=False):
        # a host that marks range answers of the threshold or more as compressed, as a minimum-size compression setting
        # does; only_when_asked: only when the request offers gzip
        def make(root):
            class C(make_handler(root, True)):
                def send_header(self, key, value):
                    super().send_header(key, value)
                    asked = 'gzip' in self.headers.get('Accept-Encoding', '')
                    if key == 'Content-Length' and self.headers.get('Range') and int(value) >= threshold and (asked or not only_when_asked):
                        super().send_header('Content-Encoding', 'gzip')
            return C
        return make

    def ignoring(root):
        # a host that ignores Range and answers with the whole file
        class I(make_handler(root, True)):
            def do_GET(self):
                return http.server.SimpleHTTPRequestHandler.do_GET(self)
        return I

    def ignoring_size_read(root):
        # a host that answers the 1-byte read with the whole file
        class S(make_handler(root, True)):
            def do_GET(self):
                if self.headers.get('Range') == 'bytes=0-0':
                    return http.server.SimpleHTTPRequestHandler.do_GET(self)
                return super().do_GET()
        return S

    def ranged(answer):
        # a host whose range answers are answer(n, data): (bytes sent, Content-Length or None for chunked) for the n bytes
        # asked from the range's start (clamped to the file), the right Content-Range, and the connection closed after it
        def make(root):
            class R(make_handler(root, True)):
                protocol_version = 'HTTP/1.1'

                def do_GET(self):
                    if not self.headers.get('Range'):
                        self.close_connection = True
                        return super().do_GET()
                    with open(self.translate_path(self.path), 'rb') as f:
                        whole = f.read()
                    a, z = self.headers['Range'].split('=')[1].split('-')
                    a, z = int(a), min(int(z), len(whole) - 1)
                    data = whole[a:]
                    sent, length = answer(z - a + 1, data)
                    self.send_response(206)
                    self.send_header('Content-Range', f'bytes {a}-{z}/{len(whole)}')
                    if length is None:
                        self.send_header('Transfer-Encoding', 'chunked')
                    else:
                        self.send_header('Content-Length', str(length))
                    self.end_headers()
                    if length is None:
                        for i in range(0, len(sent), 65536):
                            piece = sent[i:i + 65536]
                            self.wfile.write(f'{len(piece):x}\r\n'.encode() + piece + b'\r\n')
                        self.wfile.write(b'0\r\n\r\n')
                    else:
                        self.wfile.write(sent)
                    self.close_connection = True
            return R
        return make
    mib = 1024 * 1024
    chunked = ranged(lambda n, data: (data[:n], None))                                      # a correct 206 without Content-Length
    dropping = ranged(lambda n, data: (data[:n // 2], n))                                   # the connection drops halfway
    short = ranged(lambda n, data: (data[:min(n, mib)], min(n, mib)))                       # declares and sends at most 1 MiB
    cut = ranged(lambda n, data: (data[:min(n, mib)], n))                                   # declares n, drops after 1 MiB
    block_short = ranged(lambda n, data: (data[:n - 1], n - 1) if n == BLOCK_BYTES else (data[:n], n))   # one byte short
    size_read_long = ranged(lambda n, data: (data[:2], 2) if n == 1 else (data[:n], n))     # 2 bytes for the 1-byte read
    long = ranged(lambda n, data: (data[:n + 1], n + 1))                                    # one byte more than asked

    def status_for_ranges(code):
        # a host that answers every Range request with this status
        def make(root):
            class T(make_handler(root, True)):
                def do_GET(self):
                    if not self.headers.get('Range'):
                        return super().do_GET()
                    self.send_response(code)
                    self.send_header('Content-Length', '0')
                    self.end_headers()
            return T
        return make

    def from_zero(root):
        # a host that sends the right Content-Range for any range but the bytes from the file's start
        class Z(make_handler(root, True)):
            def do_GET(self):
                if not self.headers.get('Range'):
                    return super().do_GET()
                with open(self.translate_path(self.path), 'rb') as f:
                    data = f.read()
                a, z = self.headers['Range'].split('=')[1].split('-')
                a, z = int(a), min(int(z), len(data) - 1)
                self.send_response(206)
                self.send_header('Content-Range', f'bytes {a}-{z}/{len(data)}')
                self.send_header('Content-Length', str(z - a + 1))
                self.end_headers()
                self.wfile.write(data[:z - a + 1])
        return Z

    def strict_end(root):
        # a host that answers a range running past a file's end with 416 instead of the bytes up to the end
        class E(make_handler(root, True)):
            def do_GET(self):
                rng = self.headers.get('Range')
                path = self.translate_path(self.path)
                if rng and os.path.isfile(path) and int(rng.split('-')[1]) >= os.path.getsize(path):
                    self.send_response(416)
                    self.send_header('Content-Range', f'bytes */{os.path.getsize(path)}')
                    self.send_header('Content-Length', '0')
                    self.end_headers()
                    return
                return super().do_GET()
        return E

    def whole_first_read(root):
        # a host that answers the fetch backend's first read (a range of two chunks) with a 200 of the whole file
        class W(make_handler(root, True)):
            def do_GET(self):
                if self.headers.get('Range', '').endswith(f'-{2 * FETCH_CHUNK_BYTES - 1}'):
                    return http.server.SimpleHTTPRequestHandler.do_GET(self)
                return super().do_GET()
        return W

    def closing(root):
        # a host that closes the connection before answering a Range request
        class X(make_handler(root, True)):
            def do_GET(self):
                if self.headers.get('Range'):
                    self.close_connection = True
                    return
                return super().do_GET()
        return X

    def page_missing(root):
        # a host that answers the page (the folder URL and index.html) with 404 (and its usual headers)
        class M(make_handler(root, True)):
            def do_GET(self):
                if self.path in ('/', '/index.html'):
                    self.send_error(404)
                    return
                return super().do_GET()
        return M
    K4, K206, KCR, KENC = '4 MiB Range read', 'Range read answers 206', 'Content-Range and length', 'the range is not compressed'
    KSZ, KDBL, KNONE = 'the size read', '<dir>//<name>', 'a listed container can be read'
    KHTML, KISO, KIMM = 'the page players open is served', 'cross-origin isolated', 'not cached as immutable'
    KSAME = '<folder>index.html serves the same page'
    KUN, KFF = 'an unaligned Range read', 'the fetch backend\'s first read'
    KJS = 'the game script the page names'
    ranges = (K4, K206, KCR, KENC, KSZ, KUN)
    big = MERGED_BYTES + BLOCK_BYTES
    paks = 'G/Content/Paks/'
    # files: (url, bytes written, listed size; None lists the written size, MISSING lists no size)
    MISSING = object()
    shipping = [(paks + 'global.ucas', 16, None), (paks + 'pakchunk0.ucas', big, None)]
    small = [(paks + 'global.ucas', 16, None)]
    largest = [(paks + 'global.ucas', 16, None), (paks + 'b.ucas', 200 * 1024, None), (paks + 'a.ucas', 100 * 1024, None)]
    first_big = [(paks + 'global.ucas', 16, None), (paks + 'c.ucas', big, None), (paks + 'd.ucas', big + mib, None)]
    odd_sizes = [(paks + 'x.ucas', 6, '6'), (paks + 'y.ucas', 6, True), (paks + 'z.ucas', 6, MISSING), (paks + 'w.ucas', 0, None),
                 (paks + 'g.pak', 300 * 1024, None)]
    bool_only = [(paks + 'y.ucas', 6, True)]
    only_empty = [(paks + 'empty.ucas', 0, None)]
    wrong_total = [(paks + 'global.ucas', 16, None), (paks + 'pakchunk0.ucas', big, big + 1)]
    ucas_first = [(paks + 'global.ucas', 16, None), (paks + 's.ucas', 300 * 1024, None), (paks + 'p.pak', big, None)]
    parted = [(paks + 'global.ucas', 16, None), (paks + 'split.ucas', 0, 'parts'), (paks + 'pakchunk0.ucas', big, None)]
    with_utoc = shipping + [(paks + 'pakchunk0.utoc', 3000, None)]
    with_late = shipping + [(paks + 'pakchunk9.utoc', 300 * 1024, 'late')]
    with_big_pak = shipping + [(paks + 'pakchunk1.pak', 3 * mib, None)]
    # (the stage's files, the host, {every check that must fail: words its detail must hold}, the words the Content-Range
    #  check's detail must hold when it passes, what it shows)
    cases = ((shipping, correct, {}, f'pakchunk0.ucas: bytes 0-{BLOCK_BYTES - 1}/{big} {BLOCK_BYTES} bytes',
              'a correct host passes; the probes read the large container, not global.ucas'),
             (shipping, engine_server, {}, 'pakchunk0.ucas', 'the engine\'s serve.py passes'),
             (shipping, chunked, {}, 'pakchunk0.ucas', 'a correct chunked 206 (no Content-Length) passes'),
             (shipping, compressing(1, only_when_asked=True), {}, 'pakchunk0.ucas',
              'a host that compresses only when the request offers gzip passes (every range probe offers identity)'),
             (shipping, compressing(1), {K4: 'gzip', KENC: 'gzip', KSZ: 'Content-Encoding=gzip', KUN: 'Content-Encoding=gzip'}, '',
              'a host that compresses every range answer fails all four range probes'),
             (shipping, long, {K4: f'{MERGED_BYTES + 1} bytes', KCR: f'{BLOCK_BYTES + 1} bytes', KSZ: '2 bytes',
                               KUN: f'{UNALIGNED_BYTES + 1} bytes'}, '',
              'answers one byte longer than asked fail every range probe (each reads one byte past its range)'),
             (shipping, compressing(mib), {K4: 'Content-Encoding=gzip'}, '',
              'a host that compresses range answers of 1 MiB or more fails the 4 MiB read'),
             (shipping, compressing(64 * 1024), {K4: 'gzip', KENC: 'gzip', KUN: 'gzip'}, '',
              'a host that compresses range answers of 64 KiB or more fails the 4 MiB, 256 KiB and unaligned reads'),
             (shipping, short, {K4: f'{mib} bytes'}, '', 'a host that declares and sends at most 1 MiB fails the 4 MiB read'),
             (shipping, cut, {K4: 'IncompleteRead'}, '', 'a host that drops the 4 MiB answer after 1 MiB fails it, with the reason'),
             (shipping, ignoring, {K4: 'answered 200', K206: 'the host ignores Range', KCR: 'answered 200', KENC: 'answered 200',
                                   KSZ: 'answered 200', KUN: 'answered 200'}, '',
              'a host that ignores Range fails every range check, and the 256 KiB probe reads the range and one byte at most'),
             (shipping, ignoring_size_read, {KSZ: 'answered 200'}, '', 'a host that answers the 1-byte size read with the whole file fails'),
             (shipping, dropping, {K4: 'IncompleteRead', K206: 'IncompleteRead', KCR: 'IncompleteRead', KENC: 'IncompleteRead',
                                   KSZ: 'IncompleteRead', KUN: 'IncompleteRead'}, '', 'range answers whose connection drops halfway fail with the reason'),
             (shipping, closing, dict.fromkeys(ranges + (KDBL,), 'the request failed'), '',
              'a host that closes before answering a Range request fails those checks with the reason, not a traceback'),
             (shipping, block_short, {KCR: f'{BLOCK_BYTES - 1} bytes'}, '', 'a 256 KiB answer one byte short fails'),
             (shipping, size_read_long, {KSZ: '2 bytes'}, '', 'a size read that sends 2 bytes fails'),
             (shipping, status_for_ranges(416), dict.fromkeys(ranges + (KDBL,), 'answered 416'), '',
              'a host that answers ranges with 416 fails every range check, header checks included'),
             (shipping, page_missing, {KHTML: 'answered 404', KISO: 'answered 404', KIMM: 'answered 404', KJS: 'answered 404',
                                       KSAME: 'not a 200 HTML page'},
              'pakchunk0.ucas', 'a 404 for the page fails its header checks too (its COOP/COEP do not count), the same-page check '
              'and the game script check; the stage is still taken in the given folder'),
             (wrong_total, correct, {K4: f'/{big} ', KCR: f'/{big} ', KSZ: f'/{big} ', KUN: f'/{big} '}, '',
              'a size after the slash that is not the listed size fails every probe'),
             (small, correct, {}, 'global.ucas: bytes 0-15/16 16 bytes', 'a stage with only a 16-byte container passes on bytes 0-15/16'),
             (largest, correct, {}, 'b.ucas: bytes 0-204799/204800', 'without a 4 MiB container the largest one is probed'),
             (first_big, correct, {}, 'c.ucas', 'the first container of 4 MiB or more is probed, not the largest'),
             (ucas_first, correct, {}, 's.ucas: bytes 0-262143/307200', 'a .ucas is probed before a larger Content/Paks .pak'),
             (parted, correct, {}, 'pakchunk0.ucas',
              'a container listed with parts (not served at its own URL) is checked through them and never probed itself'),
             (odd_sizes, correct, {}, 'g.pak: bytes 0-262143/307200',
              'sizes that are a string, a bool, missing or 0 are never probed; the Content/Paks .pak is'),
             (shipping, from_zero, {KUN: 'not the bytes at'}, '',
              'a host that answers a range from the file\'s start (with the right Content-Range) fails the unaligned read'),
             (with_utoc, correct, {}, (KFF, 'pakchunk0.utoc: bytes=0-2097151: 206 Content-Range=bytes 0-2999/3000 3000 bytes'),
              'a short fetched file (a 3000-byte .utoc) passes its two-chunk first read'),
             (with_utoc, engine_server, {}, (KFF, 'bytes 0-2999/3000 3000 bytes'),
              'the engine\'s serve.py passes the two-chunk first read past a file\'s end'),
             (with_utoc, strict_end, {KFF: 'the engine would read it as empty'}, '',
              'a host that answers a range past a short file\'s end with 416 fails the fetch backend\'s first read'),
             (with_utoc, whole_first_read, {}, (KFF, ': 200 Content-Range= 3000 bytes'),
              'a 200 of the whole file for the first read passes (FirstFetch takes it)'),
             (with_late, strict_end, {KFF: 'bytes=0-524287'}, '', 'a file listed late is read in 256 KiB chunks (its first read asks 512 KiB)'),
             (with_big_pak, strict_end, {}, (KFF, f'pakchunk1.pak: bytes=0-{2 * mib - 1}: 206'),
              'a fetched file of two chunks or more is read within its end (no 416)'),
             (with_big_pak, ignoring, {K4: 'answered 200', K206: 'the host ignores Range', KCR: 'answered 200', KENC: 'answered 200',
                                       KSZ: 'answered 200', KUN: 'answered 200'}, (KFF, f': 200 Content-Range= {2 * mib + 1} bytes'),
              'a host that ignores Range: the first read of a 3 MiB .pak reads two chunks and one byte, not the file'),
             (bool_only, correct, {KNONE: 'no listed'}, '', 'a stage whose only container size is a bool fails and says why'),
             (only_empty, correct, {KNONE: 'no listed'}, '', 'a stage whose only container is empty fails and says why'))
    for files, host, want, note, what in cases:
        with tempfile.TemporaryDirectory() as d:
            os.makedirs(os.path.join(d, 'G', 'Content', 'Paks'))
            write_page(d)
            with open(os.path.join(d, 'sw.js'), 'w') as f:
                f.write('//')
            listing = []
            for url, size, listed in files:
                if listed == 'parts':   # listed by its one part only; its own URL is not served
                    with open(os.path.join(d, *(url + '.part0').split('/')), 'wb') as f:
                        f.write(bytes(range(256)) * (big // 256))
                    listing.append({'url': url, 'size': big, 'sha1': '0' * 40, 'parts': [{'url': url + '.part0', 'size': big, 'sha1': '0' * 40}]})
                    continue
                path = os.path.join(d, *url.split('/'))
                with open(path, 'wb') as f:
                    f.write(bytes(range(256)) * (size // 256) + bytes(range(size % 256)))
                entry = {'url': url}
                if listed == 'late':   # served by the late fetch backend (256 KiB chunks)
                    entry['late'], listed = True, None
                if listed is not MISSING:
                    entry['size'] = os.path.getsize(path) if listed is None else listed
                listing.append(entry)
            listing += [{'url': 'G/Binaries/Wasm/G.js', 'size': 2}, {'url': 'G/Binaries/Wasm/G.wasm', 'size': 8}]
            write_lists(d, listing)
            srv = None
            try:
                srv = serve(host(d))
                base = f'http://127.0.0.1:{srv.server_address[1]}/'
                r = doctor(base)
                if files is only_empty:   # the test host answers a range past a file's end as RFC 9110 says: 416 bytes */<size>
                    s, h, _ = request(base + paks + 'empty.ucas', headers={'Range': 'bytes=0-0'})
                    if s != 416 or h.get('content-range') != 'bytes */0':
                        r['checks'].append({'pass': False, 'check': 'the test host answers 416', 'detail': f'{s} {h.get("content-range")}'})
            except Exception as e:   # a host that cannot be built or a doctor() that raises fails this case only
                r = {'checks': [{'pass': False, 'check': 'the case raised', 'detail': repr(e)}]}
            finally:
                if srv:
                    srv.stop()
        failed = [c for c in r['checks'] if not c['pass']]
        named = {k for c in failed for k in want if k in c['check']}
        hit = len(named) == len(want) == len(failed) and all(any(k in c['check'] and words in c['detail'] for c in failed) for k, words in want.items())
        if isinstance(note, tuple):   # (a check that must pass, words its detail must hold)
            hit = (hit if want else not failed) and any(note[0] in c['check'] and c['pass'] and note[1] in c['detail'] for c in r['checks'])
        elif not want:
            hit = not failed and note in next((c['detail'] for c in r['checks'] if c['check'].startswith(KCR)), '')
        if host is ignoring:   # the read caps: no body for the 4 MiB and unaligned probes, the range and one byte for the others
            for key, count in ((K4, 0), (KCR, BLOCK_BYTES + 1), (KSZ, 2), (KUN, 0)):
                hit &= any(key in c['check'] and f' {count} bytes' in c['detail'] for c in r['checks'])
        ok &= hit
        print(('pass ' if hit else 'FAIL ') + what + ('' if hit else f' ({[(c["check"], c["detail"]) for c in failed]})'))
    return ok


def isolation_test():
    """The isolation verdict on both routes (host headers, the page's service worker), the .wasm's origin verdict and the
    page's URL after a redirect, on local hosts; each case names every check that must fail."""
    ok = True
    iso = 'the page is cross-origin isolated'
    same_check = '<folder>index.html serves the same page'
    wasm_check = 'the .wasm is on the page\'s origin'

    def headers_host(root):
        return make_handler(root, True)

    def bare_host(root):
        # a host without header control: no COOP/COEP/CORP, ranges answered correctly
        class B(make_handler(root, True)):
            def end_headers(self):
                http.server.SimpleHTTPRequestHandler.end_headers(self)
        return B

    def page_headers_only(root):
        # COOP/COEP on the page and the scripts (the Workers need COEP), nothing on the other files (no CORP on the .wasm)
        class P(make_handler(root, True)):
            def end_headers(self):
                if self.path.endswith(('.html', '/', '.js')):
                    self.send_header('Cross-Origin-Opener-Policy', 'same-origin')
                    self.send_header('Cross-Origin-Embedder-Policy', 'require-corp')
                http.server.SimpleHTTPRequestHandler.end_headers(self)
        return P

    def type_twice(root):
        # a header host that sends sw.js's Content-Type twice: only COOP, COEP and ACAO are judged as a joined list
        class Y(make_handler(root, True)):
            def end_headers(self):
                if self.path.startswith('/sw.js'):
                    self.send_header('Content-Type', 'text/javascript')
                super().end_headers()
        return Y

    def plain_js(root):
        class P(bare_host(root)):
            def guess_type(self, path):
                return 'text/plain' if path.endswith('.js') else super().guess_type(path)
        return P

    def redirecting(match, location, code=302):
        # a host (bare_host, or make(root) for another) that answers the URLs match() picks with a redirect to location(path)
        def make(root, inner=bare_host):
            class R(inner(root)):
                def do_GET(self):
                    if match(self.path):
                        self.send_response(code)
                        self.send_header('Location', location(self.path))
                        self.send_header('Content-Length', '0')
                        self.end_headers()
                        return
                    return super().do_GET()

                def do_HEAD(self):
                    return self.do_GET() if match(self.path) else super().do_HEAD()
            return R
        return make

    def cdn(root, extra):
        # another origin for the .wasm: no COOP/COEP, the given headers
        class C(make_handler(root, False)):
            def end_headers(self):
                for k, v in extra:   # (name, value) pairs: a name may repeat, as a header sent twice
                    self.send_header(k, v(self) if callable(v) else v)
                super().end_headers()
        return C

    def wasm_on(other):
        return lambda root: redirecting(lambda path: path.endswith('.wasm'),
                                        lambda path: f'http://127.0.0.1:{other.server_address[1]}{path}')(root, headers_host)
    sw_redirect = redirecting(lambda path: path.startswith('/sw.js?'), lambda path: '/sw.js')
    plain_sw_redirect = lambda root: redirecting(lambda path: path == '/sw.js', lambda path: '/sw.js?moved=1')(root, headers_host)
    moved_308 = redirecting(lambda path: path in ('/', '/index.html'), lambda path: '/v2' + path, 308)   # as moved, with a 308
    parser_raises = bool(page_metas(b'<html><![foo bar]></html>')[1])   # html.parser raises here in some versions (3.11)
    asked = []   # the paths the recording host was asked for

    def recording(root):
        class Q(bare_host(root)):
            def do_GET(self):
                asked.append(self.path)
                return super().do_GET()
        return Q
    def bad_first(root):
        # a host without headers whose page (the folder URL players open and its index.html) has markup the parser may not
        # read before its ue-sw-isolation 1 meta
        class F(bare_host(root)):
            def do_GET(self):
                if self.path not in ('/', '/index.html'):
                    return super().do_GET()
                body = b'<html><meta name="ue-project" content="G"><![foo bar]><meta name="ue-sw-isolation" content="1"></html>'
                self.send_response(200)
                self.send_header('Content-Type', 'text/html')
                self.send_header('Content-Length', str(len(body)))
                self.end_headers()
                self.wfile.write(body)
        return F
    def clean_urls(root):
        # a header host that redirects /v2/index.html to /v2 (its folder without the slash) and serves the page there
        class C(make_handler(root, True)):
            def do_GET(self):
                if self.path == '/v2/index.html':
                    self.send_response(301)
                    self.send_header('Location', '/v2')
                    self.send_header('Content-Length', '0')
                    self.end_headers()
                    return
                if self.path == '/v2':
                    self.path = '/v2/index.html'
                return super().do_GET()
        return C
    strip_index = redirecting(lambda path: path == '/index.html', lambda path: '/', 308)   # a host that strips index.html
    to_folder = lambda root: redirecting(lambda path: path == '/v2/index.html', lambda path: '/v2/')(root, headers_host)
    to_name = lambda root: redirecting(lambda path: path == '/v2/index.html', lambda path: '/v2/index')(root, headers_host)
    to_v3 = lambda root: redirecting(lambda path: path == '/v2/index.html', lambda path: '/v3/index.html')(root, headers_host)
    to_other_origin = lambda root: redirecting(lambda path: path == '/index.html',   # another port: another origin
                                               lambda path: f'http://127.0.0.1:{cdns[0].server_address[1]}/index.html')(root, headers_host)
    # an index.html whose markup the parser may not read, after its ue-sw-isolation 1 meta
    unreadable_meta = '1"><![foo bar]><meta name="ue-x" content="'

    def twice_host(name):
        # a host that sends COOP/COEP (and CORP), with the header name sent a second time
        def make(root):
            class T(make_handler(root, True)):
                def end_headers(self):
                    self.send_header(name, 'same-origin' if 'Opener' in name else 'require-corp')
                    super().end_headers()
            return T
        return make
    moved = redirecting(lambda path: path in ('/', '/index.html'), lambda path: '/v2' + path)   # nothing else outside /v2/

    def write_stage(root, meta, listing):
        os.makedirs(os.path.join(root, 'G', 'Binaries', 'Wasm'), exist_ok=True)
        os.makedirs(os.path.join(root, 'G', 'Content', 'Paks'), exist_ok=True)
        for page in ('index.html', 'game.html'):
            with open(os.path.join(root, page), 'w') as f:
                f.write(f'<html><head><meta name="ue-project" content="G"><meta name="ue-sw-isolation" content="{meta}"></head></html>')
        with open(os.path.join(root, 'G', 'Binaries', 'Wasm', 'G.js'), 'w') as f:
            f.write('//')
        with open(os.path.join(root, 'sw.js'), 'w') as f:
            f.write('//')
        with open(os.path.join(root, 'G', 'Binaries', 'Wasm', 'G.wasm'), 'wb') as f:
            f.write(b'\0asm' + b'\1' * 5000)
        with open(os.path.join(root, 'G', 'Content', 'Paks', 'p.ucas'), 'wb') as f:
            f.write(bytes(range(256)) * 20)
        with open(os.path.join(root, 'wasm-cache.json'), 'wb') as f:   # bytes: as written (a BOM case), else as JSON
            f.write(listing if isinstance(listing, bytes) else json.dumps(listing).encode())
        with open(os.path.join(root, 'wasm-manifest.json'), 'w') as f:   # the files the engine mounts (the page stops without it)
            json.dump([{'url': 'G/Content/Paks/p.ucas', 'size': 5120}], f)
    listing = [{'url': 'G/Binaries/Wasm/G.wasm', 'size': 5004}, {'url': 'G/Content/Paks/p.ucas', 'size': 5120}]
    with tempfile.TemporaryDirectory() as d:
        write_stage(d, '0', listing)
        cdns = []   # every started server is stopped in the finally below, whatever raises
        try:
            for extra in ((), (('Access-Control-Allow-Origin', '*'),), (('Cross-Origin-Resource-Policy', 'cross-origin'),),
                          (('Access-Control-Allow-Origin', lambda h: h.headers.get('Origin', '')),),
                          (('Access-Control-Allow-Origin', 'https://other.example'),),
                          (('Access-Control-Allow-Origin', '*'), ('access-control-allow-origin', '*'))):
                cdns.append(serve(cdn(d, extra)))
            plain_cdn, acao_cdn, corp_cdn, echo_cdn, other_cdn, twice_cdn = cdns
            # (the host, the page's ue-sw-isolation, wasm-cache.json, {check that must fail: words its detail holds} (no other
            #  check fails), words the isolation check's detail holds, the stage under /v2/, what it shows)
            cases = ((headers_host, '0', listing, {}, 'COOP=same-origin', False, 'a host that sends COOP/COEP passes'),
                     (bare_host, '1', listing, {}, 'the service worker adds them', False,
                      'a host without COOP/COEP/CORP passes for a page with ue-sw-isolation 1 (its service worker adds them)'),
                     (bare_host, '0', listing, {iso: 'bInjectIsolationHeaders'}, 'bInjectIsolationHeaders', False,
                      'a host without COOP/COEP fails isolation for a page without ue-sw-isolation, naming the setting; its '
                      'same-origin .wasm passes'),
                     (plain_js, '1', listing, {iso: 'not served as JavaScript', 'sw.js is served as JavaScript': 'sw.js?isolate=1',
                                               'the game script the page names': 'which needs a JavaScript type'},
                      'not served as JavaScript', False, 'ue-sw-isolation 1 fails when sw.js?isolate=1 is not JavaScript'),
                     (bare_host, '1', {'sw': 'off'}, {iso: '"sw": "off"'},
                      '"sw": "off"', False, 'ue-sw-isolation 1 fails when wasm-cache.json turns the service worker off'),
                     (sw_redirect, '1', listing, {iso: 'redirects', 'sw.js is served as JavaScript': 'redirects'}, 'redirects', False,
                      'ue-sw-isolation 1 fails when sw.js?isolate=1 redirects (a worker script cannot), and so does the sw.js check'),
                     (plain_sw_redirect, '0', listing, {'sw.js is served as JavaScript': 'redirects'}, 'COOP=same-origin', False,
                      'a sw.js that redirects fails the sw.js check without the meta too (redirect mode "error")'),
                     (recording, '1', listing, {}, 'the service worker adds them', ('', '/?audiothread=0'),
                      'a page URL with a query: the query drops out of every URL webdoctor derives from it'),
                     (clean_urls, '0', listing, {}, 'COOP=same-origin', ('v2', '/v2/'),
                      'a folder URL that serves the page while its index.html redirects to the folder without the slash passes (the browser loads the folder URL)'),
                     (to_folder, '0', listing, {}, 'COOP=same-origin', ('v2', '/v2/'),
                      'an index.html redirected to its folder (/v2/index.html to /v2/) is judged'),
                     (to_name, '0', listing, {same_check: '/v2/index): 404'}, 'COOP=same-origin', ('v2', '/v2/'),
                      'an index.html redirected to a missing name (/v2/index): the folder URL is judged, the same-page check fails naming it'),
                     (to_v3, '0', listing, {same_check: '/v3/index.html): 404'}, 'COOP=same-origin', ('v2', '/v2/'),
                      'an index.html redirected to a missing folder (/v3/): the folder URL is judged, the same-page check fails naming it'),
                     (to_other_origin, '0', listing, {}, 'COOP=same-origin', False,
                      'an index.html redirected to another origin that serves the same page: the folder URL players open is judged'),
                     (strip_index, '1', listing, {}, 'the service worker adds them', False,
                      'an index.html redirected to its own folder (a host that strips index.html) passes'),
                     (moved_308, '1', listing, {}, 'the service worker adds them', ('v2', '/'),
                      'a folder URL that redirects into /v2/ with a 308 is followed, as browsers do, and the stage is judged in /v2/'),
                     (bare_host, unreadable_meta, listing, {}, 'the service worker adds them', False,
                      'an index.html the parser cannot read past its ue-sw-isolation 1 meta passes: the meta was read'),
                     (bad_first, '1', listing, {iso: 'cannot be read'} if parser_raises else {},
                      'cannot be read' if parser_raises else 'the service worker adds them', False,
                      'an index.html the parser cannot read before its meta fails isolation with the reason instead of raising'),
                     (bare_host, '1', b'\xef\xbb\xbf{"sw": "off"}', {iso: '"sw": "off"'},
                      '"sw": "off"', False, 'a BOM-prefixed {"sw": "off"} turns the worker off, as the page\'s Response.json() reads it'),
                     (headers_host, '0', b'\xef\xbb\xbf' + json.dumps(listing).encode(), {}, 'COOP=same-origin', False,
                      'a BOM-prefixed file list is read, as the page reads it'),
                     (twice_host('Cross-Origin-Opener-Policy'), '0', listing, {iso: 'COOP=same-origin, same-origin'}, '', False,
                      'COOP sent twice fails isolation (the joined value is no valid item; the browser uses unsafe-none)'),
                     (twice_host('Cross-Origin-Embedder-Policy'), '0', listing, {iso: 'COEP=require-corp, require-corp'}, '', False,
                      'COEP sent twice fails isolation'),
                     (page_headers_only, '0', listing, {}, 'COOP=same-origin', False,
                      'a host that sends COOP/COEP on the page and its scripts and no CORP on its same-origin .wasm passes'),
                     (type_twice, '0', listing, {}, 'COOP=same-origin', False,
                      'a sw.js whose Content-Type line is sent twice still passes (only COOP, COEP and ACAO are joined)'),
                     (wasm_on(plain_cdn), '0', listing, {wasm_check: 'Access-Control-Allow-Origin=None'}, '', False,
                      'a .wasm redirected to another origin without CORS fails'),
                     (wasm_on(corp_cdn), '0', listing, {wasm_check: 'Access-Control-Allow-Origin=None'}, '', False,
                      'a .wasm redirected to another origin with CORP cross-origin and no CORS fails (the page fetches it with CORS)'),
                     (wasm_on(acao_cdn), '0', listing, {}, '', False,
                      'a .wasm redirected to another origin that allows every origin (Access-Control-Allow-Origin *) passes'),
                     (wasm_on(echo_cdn), '0', listing, {}, '', False,
                      'a .wasm redirected to another origin that allows the page origin by name passes'),
                     (wasm_on(twice_cdn), '0', listing, {wasm_check: 'multiple values'}, '', False,
                      'a .wasm on another origin with Access-Control-Allow-Origin sent twice fails (multiple values)'),
                     (wasm_on(other_cdn), '0', listing, {wasm_check: 'https://other.example'}, '', False,
                      'a .wasm redirected to another origin that allows a different origin fails'),
                     (moved, '1', listing, {}, 'the service worker adds them', ('v2', '/'),
                      'a folder URL that redirects into /v2/ (302) is judged in /v2/, where the page resolves its files'))
            for host, meta, files, want, note, nested, what in cases:
                # (stage folder: '', 'v2' or 'both', URL path)
                stage, path = nested if isinstance(nested, tuple) else ('v2' if nested else '', '/')
                with tempfile.TemporaryDirectory() as root:
                    for folder in (('', 'v2') if stage == 'both' else (stage,)):
                        write_stage(os.path.join(root, folder) if folder else root, meta, files)
                    srv = None
                    try:
                        srv = serve(host(root))
                        r = doctor(f'http://127.0.0.1:{srv.server_address[1]}{path}')
                    except Exception as e:
                        r = {'checks': [{'pass': False, 'check': 'doctor() raised', 'detail': repr(e)}]}
                    finally:
                        if srv:
                            srv.stop()
                failed = [c for c in r['checks'] if not c['pass']]
                detail = next((c['detail'] for c in r['checks'] if c['check'].startswith(iso)), '')
                hit = len(failed) == len(want) and all(any(k in c['check'] and words in c['detail'] for c in failed) for k, words in want.items()) \
                    and note in detail and (any(c['check'].startswith(wasm_check) for c in r['checks']) or not isinstance(files, list))
                ok &= hit
                print(('pass ' if hit else 'FAIL ') + what + ('' if hit else f' ({[(c["check"], c["detail"]) for c in failed]}; {detail})'))
        finally:
            for s in cdns:
                s.stop()
        hit = bool(asked) and asked[0] == '/?audiothread=0' and not any('audiothread' in a for a in asked[1:])
        ok &= hit
        print(('pass ' if hit else 'FAIL ') + 'the page is asked for with its query, as given; no other request carries it' + ('' if hit else f' ({asked})'))
        # a 308 is followed on every Python: urllib as it was before Python 3.11 (no http_error_308, redirect_request
        # refusing 308), with the handler on top
        base_handler = urllib.request.HTTPRedirectHandler
        saved = {k: base_handler.__dict__[k] for k in ('http_error_308', 'redirect_request') if k in base_handler.__dict__}
        real_redirect = base_handler.redirect_request

        def old_redirect(self, req, fp, code, msg, headers, newurl):
            if code == 308:
                raise urllib.error.HTTPError(req.full_url, code, msg, headers, fp)
            return real_redirect(self, req, fp, code, msg, headers, newurl)
        with tempfile.TemporaryDirectory() as root:
            write_stage(os.path.join(root, 'v2'), '0', listing)
            srv = None
            try:
                if 'http_error_308' in saved:
                    del base_handler.http_error_308
                base_handler.redirect_request = old_redirect
                srv = serve(moved_308(root))
                opener = urllib.request.build_opener(Redirects)
                with opener.open(f'http://127.0.0.1:{srv.server_address[1]}/index.html', timeout=30) as resp:
                    got = resp.geturl()
            except Exception as e:
                got = repr(e)
            finally:
                for k, v in saved.items():
                    setattr(base_handler, k, v)
                if srv:
                    srv.stop()
        hit = got.endswith('/v2/index.html')
        ok &= hit
        print(('pass ' if hit else 'FAIL ') + 'a 308 is followed like a 307 where urllib itself would refuse it' + ('' if hit else f' ({got})'))
        # the shipped template: its index.html with ue-sw-isolation 1 (as UAT writes the setting) and its sw.js, on a host
        # without headers; the template's worker still reads ?isolate=1 and isolates <scope> and <scope>index.html
        template = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'Template')
        with open(os.path.join(template, 'sw.js'), encoding='utf-8') as f:
            sw_source = f.read()
        with open(os.path.join(template, 'index.html'), encoding='utf-8') as f:
            page = f.read()
        with open(os.path.join(template, 'wasm-loader.js'), encoding='utf-8') as f:
            loader = f.read()
        tripwire = ("searchParams.get('isolate') === '1'" in sw_source and
                    "path === scope || path === scope + 'index.html'" in sw_source and
                    "p.set('isolate', '1')" in loader and "list.sw === 'off'" in loader and
                    """document.querySelector('meta[name="' + name + '"]')""" in page and
                    page.count('<meta name="ue-sw-isolation" content="0">') == 1)
        with tempfile.TemporaryDirectory() as root:
            write_stage(root, '0', listing)
            with open(os.path.join(root, 'index.html'), 'w', encoding='utf-8') as f:
                f.write(page.replace('<meta name="ue-sw-isolation" content="0">', '<meta name="ue-sw-isolation" content="1">'))
            with open(os.path.join(root, 'sw.js'), 'w', encoding='utf-8') as f:
                f.write(sw_source)
            srv = None
            try:
                srv = serve(bare_host(root))
                r = doctor(f'http://127.0.0.1:{srv.server_address[1]}/')
            except Exception as e:
                r = {'checks': [{'pass': False, 'check': 'doctor() raised', 'detail': repr(e)}]}
            finally:
                if srv:
                    srv.stop()
        c = next((c for c in r['checks'] if c['check'].startswith(iso)), {'pass': False, 'detail': ''})
        hit = tripwire and c['pass'] and 'the service worker adds them' in c['detail']
        ok &= hit
        print(('pass ' if hit else 'FAIL ') + 'the shipped template with ue-sw-isolation 1 passes on a host without headers' +
              ('' if hit else f' (template rules found: {tripwire}; {c["detail"]})'))
        # the secure context both routes need: each route's passing host, judged as if the page's URL were not a secure
        # context (a test host listens on loopback only; secure_context() itself is checked on the table below)
        global secure_context
        for host, meta, what in ((headers_host, '0', 'with COOP/COEP from the host'), (bare_host, '1', 'with ue-sw-isolation 1')):
            write_stage(d, meta, listing)
            real, srv = secure_context, None
            try:
                secure_context = lambda url: False
                srv = serve(host(d))
                r = doctor(f'http://127.0.0.1:{srv.server_address[1]}/')
            except Exception as e:
                r = {'checks': [{'pass': False, 'check': 'doctor() raised', 'detail': repr(e)}]}
            finally:
                secure_context = real
                if srv:
                    srv.stop()
            failed = [c for c in r['checks'] if not c['pass']]
            hit = (len(failed) == 1 and failed[0]['check'].startswith(iso) and 'not a secure context' in failed[0]['detail'] and
                   'service worker adds' not in failed[0]['detail'] and 'bInjectIsolationHeaders' not in failed[0]['detail'])
            ok &= hit
            print(('pass ' if hit else 'FAIL ') + 'a page that is not a secure context fails isolation, ' + what +
                  ('' if hit else f' ({[(c["check"], c["detail"]) for c in failed]})'))
    table = {'https://game.example.com/': True, 'http://localhost:8000/': True, 'http://game.localhost/': True,
             'http://127.0.0.1/': True, 'http://127.8.9.10/': True, 'http://[::1]:8000/': True, 'http://192.0.2.1/': False,
             'http://game.example.com/': False, 'http://localhost.example.com/': False, 'ftp://localhost/': False}
    wrong = [u for u, want in table.items() if secure_context(u) != want]
    ok &= not wrong
    print(('pass' if not wrong else 'FAIL') + ' secure contexts: https and loopback http only' + (f' ({wrong})' if wrong else ''))
    origins = {'http://127.0.0.1:80/a': 'http://127.0.0.1', 'HTTPS://Game.Example.com:443/x': 'https://game.example.com',
               'http://[::1]:8000/': 'http://[::1]:8000', 'https://cdn.example.com:8443/g.wasm': 'https://cdn.example.com:8443',
               'https://\u4f8b\u3048.\u30c6\u30b9\u30c8/': 'https://xn--r8jz45g.xn--zckzah'}
    wrong = [u for u, want in origins.items() if origin(u) != want]
    ok &= not wrong
    print(('pass' if not wrong else 'FAIL') + ' origins serialize as the browser does, a Unicode host as punycode' + (f' ({wrong})' if wrong else ''))
    # the Origin header the .wasm request sends for a page on a Unicode host goes out (http.client sends Latin-1 only)
    with tempfile.TemporaryDirectory() as empty:
        srv = None
        try:
            srv = serve(make_handler(empty, True))
            status, h, _ = request(f'http://127.0.0.1:{srv.server_address[1]}/', method='HEAD', read=False,
                                   headers={'Origin': origin('https://\u4f8b\u3048.\u30c6\u30b9\u30c8/')})
            hit = ERROR not in h and status != 0
        except Exception as e:
            hit, h = False, {ERROR: repr(e)}
        finally:
            if srv:
                srv.stop()
    ok &= hit
    print(('pass' if hit else 'FAIL') + ' a page on a Unicode host sends its Origin header in ASCII' + ('' if hit else f' ({h.get(ERROR)})'))
    return ok


def wasm_parts_test():
    """A .wasm listed with parts, on local hosts: the parts are checked, the .wasm's own URL is not requested."""
    ok = True
    kparts, ksum, korigin = 'the .wasm\'s parts answer 200', 'the .wasm\'s parts add up', 'the .wasm\'s parts are on the page'
    asked = []

    def host(root, drop=None, elsewhere=None):
        # drop: a part answered 404; elsewhere: a server that part 1 is redirected to (another origin)
        class P(make_handler(root, True)):
            def do_GET(self):
                asked.append(self.path)
                if drop and self.path.split('?')[0].endswith(drop):
                    self.send_error(404)
                    return
                if elsewhere and self.path.split('?')[0].endswith('G.wasm.1'):
                    self.send_response(302)
                    self.send_header('Location', f'http://127.0.0.1:{elsewhere.server_address[1]}{self.path}')
                    self.send_header('Content-Length', '0')
                    self.end_headers()
                    return
                return super().do_GET()
        return P
    body = b'\0asm' + bytes(range(256)) * 40
    cut = len(body) // 2
    # (the listing's part sizes (None: no size field, as the page's own listings), the size listed for the .wasm, a part the
    #  host drops, part 1 on another origin, the checks that must fail, what it shows)
    cases = (((cut, len(body) - cut), len(body), None, False, [], 'a .wasm listed with two parts passes, its own URL never asked for'),
             ((None, None), len(body), None, False, [], 'parts listed as {url, sha1} only (no part sizes) pass on the .wasm\'s size'),
             ((cut, len(body) - cut), len(body), 'G.wasm.1', False, [kparts, ksum, korigin],
              'a missing part fails every parts check with the reason (answered 404)'),
             ((cut + 1, len(body) - cut), len(body), None, False, [kparts], 'a part listed one byte longer than it is fails'),
             ((cut, len(body) - cut), len(body) + 1, None, False, [ksum], 'parts that do not add up to the .wasm\'s listed size fail'),
             ((cut, len(body) - cut), float(len(body) + 1), None, False, [ksum],
              'a .wasm size listed as a float with no fractional part is a size: parts that do not add up to it fail'),
             ((float(cut), len(body) - cut), float(len(body)), None, False, [], 'sizes listed as whole floats that match pass'),
             ((cut, len(body) - cut), len(body), None, True, [korigin], 'a part redirected to another origin without CORS fails'),
             ((cut, len(body) - cut), len(body), None, False, ['the .wasm is listed with parts the data cache can read'],
              'a .wasm listed with parts on a page opened with ?sw=0 fails: no data cache joins them', '?sw=0'))
    for sizes, listed, drop, foreign, want, what, *query in cases:
        query = query[0] if query else ''
        asked.clear()
        with tempfile.TemporaryDirectory() as d:
            os.makedirs(os.path.join(d, 'G', 'Binaries', 'Wasm'))
            os.makedirs(os.path.join(d, 'G', 'Content', 'Paks'))
            write_page(d)
            with open(os.path.join(d, 'sw.js'), 'w') as f:
                f.write('//')
            for i, (a, z) in enumerate(((0, cut), (cut, len(body)))):
                with open(os.path.join(d, 'G', 'Binaries', 'Wasm', f'G.wasm.{i}'), 'wb') as f:
                    f.write(body[a:z])
            with open(os.path.join(d, 'G', 'Content', 'Paks', 'p.ucas'), 'wb') as f:
                f.write(bytes(range(256)) * 20)
            listing = [{'url': 'G/Binaries/Wasm/G.wasm', 'size': listed, 'sha1': hashlib.sha1(body).hexdigest(),
                        'parts': [dict({'url': f'G/Binaries/Wasm/G.wasm.{i}', 'sha1': f'{i}' * 40}, **({} if n is None else {'size': n}))
                                  for i, n in enumerate(sizes)]},
                       {'url': 'G/Content/Paks/p.ucas', 'size': 5120}]
            write_lists(d, listing)
            srv = other = None
            try:
                other = serve(make_handler(d, False)) if foreign else None
                srv = serve(host(d, drop, other))
                r = doctor(f'http://127.0.0.1:{srv.server_address[1]}/{query}')
            except Exception as e:
                r = {'checks': [{'pass': False, 'check': 'the case raised', 'detail': repr(e)}]}
            finally:
                for x in (srv, other):
                    if x:
                        x.stop()
        failed = [c['check'] for c in r['checks'] if not c['pass']]
        hit = len(failed) == len(want) and all(any(w in f for f in failed) for w in want) and \
            not any(a.split('?')[0].endswith('/G.wasm') for a in asked) and \
            (bool(query) or any(a == f'/G/Binaries/Wasm/G.wasm.0?v={"0" * 40}' for a in asked))
        ok &= hit
        print(('pass ' if hit else 'FAIL ') + what + ('' if hit else f' ({[(c["check"], c["detail"]) for c in r["checks"] if not c["pass"]]})'))
    return ok


def browser_rules_test():
    """The part urls webdoctor checks (plain segments) and the ones it names instead, mixed content on redirects (a
    part's and the whole .wasm's), and a redirect to a port the socket API rejects, on local hosts. A page on 127.0.0.1 is a
    secure context; http://0.0.0.0 is not trustworthy."""
    ok = True
    kparts, korigin, ktype = 'the .wasm\'s parts answer 200', 'the .wasm\'s parts are on the page', 'the .wasm is served as application/wasm'
    global mixed
    table = {('https://game.example/', 'http://cdn.example/x'): True, ('https://game.example/', 'http://127.0.0.1/x'): False,
             ('https://game.example/', 'http://localhost:8/x'): False, ('https://game.example/', 'https://cdn.example/x'): False,
             ('http://localhost/', 'http://cdn.example/x'): False, ('http://game.example/', 'http://cdn.example/x'): False}
    wrong = [k for k, want in table.items() if mixed(*k) != want]
    ok &= not wrong
    print(('pass' if not wrong else 'FAIL') + ' mixed content: an https page and an http URL that is not loopback' + (f' ({wrong})' if wrong else ''))
    ksum, kcors, kwhole = 'the .wasm\'s parts add up', 'the .wasm is on the page', 'the whole-file .wasm GET'
    asked = []
    body = b'\0asm' + bytes(range(256)) * 40
    cut = len(body) // 2
    blocked = 'http://0.0.0.0:9'   # not potentially trustworthy, and refused at once if it were ever asked for
    stage_tool = 'a part webdoctor can check'

    def host(root, moved=None, location=None):
        # moved: a path ending that the host redirects to location (the blocked origin unless given)
        class P(make_handler(root, True)):
            def do_GET(self):
                asked.append(self.path)
                if moved and self.path.split('?')[0].endswith(moved):
                    self.send_response(302)
                    self.send_header('Location', (location or blocked) + self.path)
                    self.send_header('Content-Length', '0')
                    self.end_headers()
                    return
                return super().do_GET()
        return P
    # (part 1's url and sha1 in the listing, whether the .wasm is listed with parts, the path the host redirects and where to,
    #  the checks that must fail: words their details hold, a request the host must have seen, what it shows)
    plain, hexa = 'G/Binaries/Wasm/G.wasm.1', '1' * 40
    named = (lambda words: {kparts: words, korigin: stage_tool, ksum: stage_tool})
    cases = ((plain, hexa, True, None, None, {}, f'/G/Binaries/Wasm/G.wasm.1?v={hexa}',
              'a part url of plain segments is requested at <stage folder>/<url>?v=<sha1> and passes'),
             ('../G/G.wasm.1', hexa, True, None, None, named('not a plain relative path'), '', 'a part url with a dot segment fails by name'),
             ('//cdn.example/G.wasm.1', hexa, True, None, None, named('not a plain relative path'), '', 'a scheme-relative part url fails by name'),
             ('https://\u4f8b\u3048.\u30c6\u30b9\u30c8/G/G.wasm.1', hexa, True, None, None, named('not a plain relative path'), '',
              'a part url on a Unicode host fails by name, without a request'),
             ('G/Binaries/Wasm/G%20wasm.1', hexa, True, None, None, named('not a plain relative path'), '',
              'a part url with % fails by name'),
             ('G\\Binaries\\Wasm\\G.wasm.1', hexa, True, None, None, named('not a plain relative path'), '',
              'a part url with a backslash fails by name'),
             (plain + '?x=1', hexa, True, None, None, named('not a plain relative path'), '', 'a part url with a query fails by name'),
             (plain + '#f', hexa, True, None, None, named('not a plain relative path'), '', 'a part url with a fragment fails by name'),
             ('https://127.0.0.1:99999/G/Binaries/Wasm/G.wasm.1', hexa, True, None, None, named('not a plain relative path'), '',
              'a part url with an invalid port fails by name, without a request or a traceback'),
             ('http://[bad/G/Binaries/Wasm/G.wasm.1', hexa, True, None, None, named('not a plain relative path'), '',
              'a part url the browser\'s URL parser rejects fails by name, without a request or a traceback'),
             (plain, 'z' * 40, True, None, None, named('its sha1 is not 40 hex digits'), '', 'a part sha1 that is not 40 hex digits fails by name'),
             (plain, hexa, True, '.1', None, {kparts: 'mixed content', korigin: 'mixed content', ksum: 'mixed content'}, '',
              'a part redirected from an https page to an http URL that is not loopback fails (the browser blocks it)'),
             (plain, hexa, False, 'G.wasm', None, {ktype: 'mixed content', kcors: 'mixed content', kwhole: 'mixed content'}, '',
              'the whole .wasm redirected from an https page to an http URL that is not loopback fails too'),
             (plain, hexa, True, '.1', 'http://127.0.0.1:18446744073709551616', {kparts: 'the request failed',
                                                                                  korigin: 'the request failed', ksum: 'the request failed'}, '',
              'a part redirected to a port too large for the socket API fails with the reason, not a traceback'))
    with tempfile.TemporaryDirectory() as d:   # request() itself: a redirect hop and a first URL, for an https page
        srv = serve(host(d, 'x'))
        try:
            hop = request(f'http://127.0.0.1:{srv.server_address[1]}/x', page='https://game.example/')
            same = request(f'http://127.0.0.1:{srv.server_address[1]}/x', page='http://game.example/')
        finally:
            srv.stop()
        first = request('http://192.0.2.1/x', page='https://game.example/')
    hit = 'mixed content' in hop[1].get(ERROR, '') and 'mixed content' in first[1].get(ERROR, '') and \
        'mixed content' not in same[1].get(ERROR, '')
    ok &= hit
    print(('pass ' if hit else 'FAIL ') + 'request() refuses mixed content for an https page, on a redirect and on the first URL, '
          'and not for an http page' + ('' if hit else f' ({hop[1].get(ERROR)}; {first[1].get(ERROR)}; {same[1].get(ERROR)})'))
    real_mixed = mixed
    for url1, sha1_1, parted, moved, location, want, seen, what in cases:
        asked.clear()
        with tempfile.TemporaryDirectory() as d:
            w = os.path.join(d, 'G', 'Binaries', 'Wasm')
            os.makedirs(w)
            os.makedirs(os.path.join(d, 'G', 'Content', 'Paks'))
            write_page(d)
            with open(os.path.join(d, 'sw.js'), 'w') as f:
                f.write('//')
            for name, data in (('G.wasm', body), ('G.wasm.0', body[:cut]), ('G.wasm.1', body[cut:])):
                with open(os.path.join(w, name), 'wb') as f:
                    f.write(data)
            with open(os.path.join(d, 'G', 'Content', 'Paks', 'p.ucas'), 'wb') as f:
                f.write(bytes(range(256)) * 20)
            entry = {'url': 'G/Binaries/Wasm/G.wasm', 'size': len(body), 'sha1': hashlib.sha1(body).hexdigest()}
            if parted:
                entry['parts'] = [{'url': 'G/Binaries/Wasm/G.wasm.0', 'sha1': '0' * 40}, {'url': url1, 'sha1': sha1_1}]
            write_lists(d, [entry, {'url': 'G/Content/Paks/p.ucas', 'size': 5120}])
            srv = None
            try:
                # the local page is on http: judge its requests as an https page's, so the doctor's plumbing is what is tested
                mixed = (lambda page, url: not secure_context(url)) if moved and not location else real_mixed
                srv = serve(host(d, moved, location))
                r = doctor(f'http://127.0.0.1:{srv.server_address[1]}/')
            except Exception as e:
                r = {'checks': [{'pass': False, 'check': 'the case raised', 'detail': repr(e)}]}
            finally:
                mixed = real_mixed
                if srv:
                    srv.stop()
        failed = [c for c in r['checks'] if not c['pass']]
        hit = len(failed) == len(want) and all(any(k in c['check'] and words in c['detail'] for c in failed) for k, words in want.items()) \
            and (not seen or seen in asked)
        ok &= hit
        print(('pass ' if hit else 'FAIL ') + what + ('' if hit else f' ({[(c["check"], c["detail"]) for c in failed]}; {asked})'))
    return ok


def listing_test():
    """wasm-cache.json read by the page's rules (entries the page cannot read, sizes the data cache compares, the kill
    switch, wasm-manifest.json) and every entry listed with parts checked through its parts (a container's as 2-byte
    ranges, the .wasm's read whole, joined and hashed), on local hosts. Each case names every check that must fail."""
    ok = True
    asked = []
    drop = object()   # a field left out of an entry
    wasm_body = b'\0asm' + bytes(range(256)) * 40
    cut = len(wasm_body) // 2
    pak = bytes(range(256)) * 20
    big = bytes(range(256)) * 1024   # a container listed with two parts
    half = len(big) // 2
    sha = lambda data: hashlib.sha1(data).hexdigest()
    W, P, S = 'G/Binaries/Wasm/G.wasm', 'G/Content/Paks/p.ucas', 'G/Content/Paks/s.ucas'
    stage_files = {W + '.0': wasm_body[:cut], W + '.1': wasm_body[cut:], P: pak, S + '.0': big[:half], S + '.1': big[half:],
                   'G/Binaries/Wasm/G.js': b'//', W: wasm_body}   # the whole .wasm too: the glue asks for it under the kill switch

    def wasm_entry(**fields):
        e = {'url': W, 'size': len(wasm_body), 'sha1': sha(wasm_body),
             'parts': [{'url': W + '.0', 'sha1': sha(wasm_body[:cut]), 'size': cut},
                       {'url': W + '.1', 'sha1': sha(wasm_body[cut:]), 'size': len(wasm_body) - cut}]}
        e.update(fields)
        return {k: v for k, v in e.items() if v is not drop}
    pak_entry = {'url': P, 'size': len(pak), 'sha1': sha(pak)}
    split_entry = {'url': S, 'size': len(big), 'sha1': sha(big),
                   'parts': [{'url': S + '.0', 'sha1': sha(big[:half])}, {'url': S + '.1', 'sha1': sha(big[half:])}]}

    def host(root, html=None, no_range=None, script_to=None, cut_script=False, script_type=None, to_other=('/G.js',), coded=None):
        # html: a path ending the host answers with its HTML page (a host's fallback for a missing file); no_range: a path
        # prefix whose Range requests the host answers with the whole file (200 and its Content-Length); script_to: an origin
        # the game script redirects to; cut_script: the script's answer ends before its Content-Length
        class L(make_handler(root, True)):
            def do_GET(self):
                asked.append(self.path)
                path = self.path.split('?')[0]
                if script_to and path.endswith(tuple(to_other)):   # these paths redirect to the other origin
                    self.send_response(302)
                    self.send_header('Location', script_to + self.path)
                    self.send_header('Content-Length', '0')
                    self.end_headers()
                    return
                coding = next((c for p, c in (coded or {}).items() if path.endswith(p)), None)
                if coding and coding.endswith('-if-asked'):   # a .br sibling served only to a request that offers br
                    coding = coding[:-len('-if-asked')] if 'br' in self.headers.get('Accept-Encoding', '') else None
                elif coding == 'gzip-or-stale-br':   # on the fly: gzip to a request without br, a different br copy to one with it
                    coding = 'stale-br-stub' if 'br' in self.headers.get('Accept-Encoding', '') else 'gzip'
                stacked = {   # two codings (deflate then gzip, or gzip twice), and bombs in either layer of deflate, gzip
                    'deflate,gzip': ('deflate, gzip', lambda b: gzip.compress(zlib.compress(b))),
                    'gzip,gzip': ('gzip, gzip', lambda b: gzip.compress(gzip.compress(b))),
                    # its gzip layer: a valid deflate stream past the bound (2 MiB of zeros in stored blocks), which decodes to 2 MiB
                    'bomb-layer1': ('deflate, gzip', lambda b: gzip.compress(zlib.compress(bytes(2 << 20), 0))),
                    'bomb-layer2': ('deflate, gzip', lambda b: gzip.compress(zlib.compress(bytes(8 << 20)))),   # its body: 8 MiB
                    'gzip,deflate': ('gzip, deflate', lambda b: zlib.compress(gzip.compress(b))),   # deflate decoded first
                    # its deflate layer: a valid gzip stream past the bound (2 MiB of zeros, stored), which decodes to 2 MiB
                    'bomb-deflate-layer1': ('gzip, deflate', lambda b: zlib.compress(gzip.compress(bytes(2 << 20), compresslevel=0))),
                    'wire-past-bound': ('', lambda b: b + bytes(2 << 20)),   # no coding, its bytes on the wire past the bound
                }.get(coding)
                if stacked and 'Range' not in self.headers:
                    data = stacked[1](open(self.translate_path(path), 'rb').read())
                    self.send_response(200)
                    self.send_header('Content-Type', 'application/octet-stream')
                    if stacked[0]:
                        self.send_header('Content-Encoding', stacked[0])
                    self.send_header('Content-Length', str(len(data)))
                    self.end_headers()
                    self.wfile.write(data)
                    return
                if coding and 'Range' not in self.headers:
                    # the file with this Content-Encoding: gzip; br-stub (zlib bytes, which the test's stub decoder reads as br);
                    # stale-br-stub (another file's bytes as such a sibling); br (raw bytes no decoder reads); bad-gzip (not gzip);
                    # gzip2 (its two halves as two gzip members, cat a.gz b.gz); gzip+member (the whole file, then a second member)
                    data = open(self.translate_path(path), 'rb').read()
                    data = (gzip.compress(data) if coding == 'gzip' else b'not gzip' if coding == 'bad-gzip' else
                            gzip.compress(data[:len(data) // 2]) + gzip.compress(data[len(data) // 2:]) if coding == 'gzip2' else
                            gzip.compress(data) + gzip.compress(b'more') if coding == 'gzip+member' else
                            zlib.compress(data) if coding == 'br-stub' else zlib.compress(b'// stale and longer') if coding == 'stale-br-stub' else data)
                    self.send_response(200)
                    self.send_header('Content-Type', 'text/javascript' if path.endswith('.js') else 'application/wasm' if path.endswith('.wasm')
                                     else 'application/octet-stream')
                    self.send_header('Content-Encoding', 'gzip' if coding in ('bad-gzip', 'gzip2', 'gzip+member') else 'br' if coding.startswith(('br', 'stale-br')) else coding)
                    self.send_header('Content-Length', str(len(data)))
                    self.end_headers()
                    self.wfile.write(data)
                    return
                if path.endswith('/G.js') and (cut_script or script_type):
                    if script_type:   # the script, served with this Content-Type
                        data = open(os.path.join(root, 'G', 'Binaries', 'Wasm', 'G.js'), 'rb').read()
                        self.send_response(200)
                        self.send_header('Content-Type', script_type)
                        self.send_header('Content-Length', str(len(data)))
                        self.end_headers()
                        self.wfile.write(data)
                    elif script_to:
                        self.send_response(302)
                        self.send_header('Location', script_to + self.path)
                        self.send_header('Content-Length', '0')
                        self.end_headers()
                    else:
                        self.send_response(200)
                        self.send_header('Content-Type', 'text/javascript')
                        self.send_header('Content-Length', '1000')
                        self.end_headers()
                        self.wfile.write(b'//')
                        self.close_connection = True
                    return
                if html and path.endswith(html):   # the fallback page, honouring Range as a static host does
                    page = b'<html><body>Not here</body></html>'
                    ranged = 'Range' in self.headers
                    self.send_response(206 if ranged else 200)
                    self.send_header('Content-Type', 'text/html; charset=utf-8')
                    if ranged:
                        self.send_header('Content-Range', f'bytes 0-1/{len(page)}')
                        page = page[:2]
                    self.send_header('Content-Length', str(len(page)))
                    self.end_headers()
                    self.wfile.write(page)
                    return
                if no_range and path.startswith(no_range) and 'Range' in self.headers:
                    del self.headers['Range']
                return super().do_GET()
        return L

    def script_host(root, acao=None, corp=None, br=False):
        # another origin serving the stage's files, with the given Access-Control-Allow-Origin and
        # Cross-Origin-Resource-Policy only (no other isolation header); br: its .js files labelled Content-Encoding br
        # (raw bytes, which no decoder reads)
        class O(http.server.SimpleHTTPRequestHandler):
            def __init__(self, *a, **k):
                super().__init__(*a, directory=root, **k)

            def do_GET(self):
                if br and self.path.split('?')[0].endswith('.js'):
                    data = open(self.translate_path(self.path.split('?')[0]), 'rb').read()
                    self.send_response(200)
                    self.send_header('Content-Type', 'text/javascript')
                    self.send_header('Content-Encoding', 'br')
                    self.send_header('Content-Length', str(len(data)))
                    self.end_headers()
                    self.wfile.write(data)
                    return
                return super().do_GET()

            def log_message(self, *a):
                pass

            def guess_type(self, path):
                return 'text/javascript' if path.endswith('.js') else super().guess_type(path)

            def end_headers(self):
                for name, value in (('Access-Control-Allow-Origin', acao), ('Cross-Origin-Resource-Policy', corp)):
                    if value:
                        self.send_header(name, value)
                super().end_headers()
        return O
    KDROP, KSIZE, KREAD = 'every wasm-cache.json entry is an object', 'every size the data cache compares', 'is listed with parts the data cache can read'
    KWP, KWO, KWSUM, KHASH = "the .wasm's parts answer 200", "the .wasm's parts are on the page", "the .wasm's parts add up", "the .wasm's joined parts hash"
    KSP, KSO, KSSUM = f"{S}'s parts answer a 2-byte range", f"{S}'s parts are on the page", f"{S}'s parts add up"
    KLIST, KMAN, K4 = 'wasm-cache.json lists the files', 'wasm-manifest.json lists the files', '4 MiB Range read'
    # (wasm-cache.json, wasm-manifest.json (None: the listing's engine files, False: none), files changed from stage_files (None: not written), host options,
    #  {every check that must fail: words its detail holds}, (a check that must pass, words its detail holds) or None, what)
    cases = (([wasm_entry(), split_entry, pak_entry], None, {}, {}, {}, (KSP, f'2 parts, {len(big)} bytes'),
              'a .wasm and a container listed with parts pass; the container\'s parts are read as 2-byte ranges'),
             ([wasm_entry(), split_entry, pak_entry], None, {}, {}, {}, (KHASH, f'sha1 {sha(wasm_body)}, listed {sha(wasm_body)}'),
              'the .wasm\'s joined parts are hashed against its sha1'),
             ([wasm_entry(), split_entry, pak_entry], None, {}, {'no_range': '/' + S + '.'}, {}, (KSP, f'2 parts, {len(big)} bytes'),
              'a container\'s parts on a host that answers their ranges with the whole file are sized by its Content-Length'),
             ([wasm_entry(), split_entry, pak_entry], None, {S + '.1': None}, {},
              {KSP: 'part 1 G/Content/Paks/s.ucas.1: 404', KSO: 'answered 404', KSSUM: 'answered 404'}, None,
              'a container\'s missing part fails its parts checks with the reason'),
             ([wasm_entry(sha1=drop), pak_entry], None, {}, {}, {KREAD: 'its url or sha1 is not set'}, None,
              'a .wasm listed with parts but no sha1 fails by name (the data cache does not serve it)'),
             ([wasm_entry(late=True), pak_entry], None, {}, {}, {KREAD: 'listed late'}, None,
              'a .wasm listed late with parts fails by name (the page stops on it)'),
             ([wasm_entry(parts={'url': W + '.0'}), pak_entry], None, {}, {}, {KREAD: 'not a non-empty list of parts'}, None,
              'parts that are not a list fail by name'),
             ([wasm_entry(sha1=sha(b'other')), pak_entry], None, {}, {}, {KHASH: f'sha1 {sha(wasm_body)}, listed {sha(b"other")}'}, None,
              'joined parts that do not hash to the .wasm\'s sha1 fail'),
             ([wasm_entry(sha1='v7'), pak_entry], None, {}, {}, {}, (KHASH, 'not compared'),
              'a .wasm sha1 that is not 40 hex digits is not compared (the data cache does not compare it either)'),
             ([wasm_entry(size=0), pak_entry], None, {}, {}, {}, (KWSUM, 'no size listed'),
              'a .wasm size of 0 is not compared, as the data cache reads it (entry.size && ...)'),
             ([wasm_entry(), pak_entry], None, {}, {'html': '/' + W + '.1'},
              {KWP: 'part 1 G/Binaries/Wasm/G.wasm.1: missing (answered with an HTML page)', KWSUM: 'listed', KHASH: 'listed'}, None,
              'a part answered with the host\'s HTML page is named as missing'),
             ([wasm_entry(), pak_entry], None, {W + '.1': wasm_body[cut:] + b'!'}, {},
              {KWP: f'200 more than {len(wasm_body) - cut} bytes', KWSUM: 'at least'}, None,
              'a part longer than its listed size is read to that size and one byte, and named "more than N bytes"'),
             ([None, 5, {'url': 7}, wasm_entry(), pak_entry], None, {}, {}, {KDROP: 'entry 0: null; entry 1: 5; entry 2: {"url": 7}'},
              (KWP, '2 parts'), 'entries that are not objects with a string url are named, and the rest are still checked'),
             ([pak_entry, {'url': 'G/x.bin', 'size': '12', 'sha1': '1' * 40}, {'url': 'G/y.bin', 'size': True, 'sha1': '2' * 40},
               {'url': 'G/z.bin', 'size': '12'}, {'url': 'G/w.bin', 'size': 0, 'sha1': '3' * 40}, wasm_entry()], None, {}, {},
              {KSIZE: 'G/x.bin: size "12" is not a byte count, so no file matches it; G/y.bin: size true is not'}, None,
              'a set size the data cache compares that is not a byte count fails, for entries it serves only'),
             ({'sw': 'off'}, [{'url': P, 'size': len(pak)}], {}, {}, {}, (K4, 'p.ucas'),
              'the kill switch {"sw": "off"} passes, and the probes read the files wasm-manifest.json lists'),
             ({'sw': 'off'}, False, {}, {}, {KMAN: 'answered 404'}, None,
              'the kill switch without wasm-manifest.json fails (the page stops without it)'),
             ([wasm_entry(), pak_entry], False, {}, {}, {KMAN: 'answered 404'}, (KWP, '2 parts'),
              'a stage with a list but no wasm-manifest.json fails (the page reads it first on every load)'),
             ([wasm_entry(), pak_entry], [None, {'url': P, 'size': len(pak)}], {}, {}, {KMAN: 'entry 0: null'}, None,
              'a wasm-manifest.json entry that is not an object with a string url fails by name'),
             ([wasm_entry(), pak_entry], None, {}, {}, {}, (K4, 'p.ucas'), 'a stage with both lists passes'),
             ([wasm_entry(parts=[]), pak_entry], None, {}, {}, {KREAD: 'not a non-empty list of parts'}, None,
              'an empty list of parts fails by name (the data cache would join nothing)'),
             ([wasm_entry(size=(1 << 30) + 1), pak_entry], None, {}, {}, {KREAD: 'over 1 GiB'}, None,
              'a file listed with parts over 1 GiB fails by name (the data cache never joins it, sw.js cacheable())'),
             ([wasm_entry(), split_entry, pak_entry], None, {}, {'html': '/' + S + '.1'},
              {KSP: 'part 1 G/Content/Paks/s.ucas.1: missing (answered with an HTML page)', KSSUM: 'listed'}, None,
              'a container part answered with the host\'s HTML page, as a 206 to its range, is named as missing'),
             ([wasm_entry(), dict(split_entry, parts=[dict(split_entry['parts'][0], size=half), dict(split_entry['parts'][1], size=half + 1)]),
               pak_entry], None, {}, {}, {KSP: f'part 1 G/Content/Paks/s.ucas.1: 206 {half} bytes, listed {half + 1}'}, None,
              'a container part whose listed size is not its size fails'))
    stale = big[half:half + 5] + bytes(5) + big[half + 10:]   # part 1 of the same size with other bytes (a stale part)
    KSH = f"{S}'s joined parts hash"
    KJS = 'the game script the page names'
    shipping = {'G/Binaries/Wasm/G.js': None, 'G/Binaries/Wasm/G-Wasm-Shipping.js': b'locateFile("G.wasm")'}
    reads_blob = {'G/Binaries/Wasm/G.js': b'var a = Module.mainScriptUrlOrBlob;'}
    off_list = [{'url': P, 'size': len(pak)}]
    shipping_listed = {'url': 'G/Binaries/Wasm/G-Wasm-Shipping.js', 'size': 20, 'sha1': sha(b'locateFile("G.wasm")')}
    script_entry = {'url': 'G/Binaries/Wasm/G.js', 'size': 2, 'sha1': sha(b'//')}
    ship = b'locateFile("G.wasm")'   # a Shipping glue that asks for G.wasm
    noise = b''.join(hashlib.sha256(i.to_bytes(2, 'little')).digest() for i in range(400))   # incompressible, 12800 bytes
    nh = len(noise) // 2
    noisy = {'url': W, 'size': len(noise), 'sha1': sha(noise),
             'parts': [{'url': W + '.0', 'sha1': sha(noise[:nh]), 'size': nh}, {'url': W + '.1', 'sha1': sha(noise[nh:]), 'size': len(noise) - nh}]}
    cases += (({'sw': 'off'}, off_list, reads_blob, {'other': {'acao': '*'}}, {}, (KJS, 'from its fetch() Blob'),
               'a script on another origin passes through the page\'s fetch() Blob: it reads mainScriptUrlOrBlob and allows the page'),
              ({'sw': 'off'}, off_list, reads_blob, {'other': {}}, {KJS: 'Access-Control-Allow-Origin * or the page\'s origin (none)'}, None,
               'a script on another origin that does not allow the page fails (the fetch is refused, its URL cannot start Workers)'),
              ({'sw': 'off'}, off_list, {}, {'other': {'corp': 'cross-origin'}}, {KJS: 'a Worker loads only its page\'s origin'}, None,
               'a script on another origin loaded by URL fails even with CORP cross-origin: the pthread Workers start from that URL'),
              ({'sw': 'off'}, off_list, {}, {'other': {'acao': '*'}}, {KJS: 'it does not)'}, None,
               'a script on another origin that does not read mainScriptUrlOrBlob fails: CORS alone leaves the by-URL route'),
              ({'sw': 'off'}, off_list, {}, {'cut_script': True}, {KJS: 'IncompleteRead'}, None,
               'a script whose answer ends before its Content-Length fails with the reason'),
              ({'sw': 'off'}, off_list, reads_blob, {'script_type': 'application/octet-stream'}, {}, (KJS, 'from its fetch() Blob'),
               'a script run from its Blob passes with any Content-Type (the page types the Blob itself)'),
              ({'sw': 'off'}, off_list, {}, {'script_type': 'application/octet-stream'}, {KJS: 'which needs a JavaScript type'}, None,
               'a script run by URL fails without a JavaScript type'),
              ([wasm_entry(parts=[{'url': W + '.0', 'sha1': sha(wasm_body[:cut]), 'size': cut},
                                  {'url': W + '.1', 'sha1': sha(wasm_body[cut:]), 'size': 10 ** 9}]), pak_entry], None,
               {W + '.1': wasm_body[cut:] + bytes(len(wasm_body))}, {},
               {KWP: f'=part 1 G/Binaries/Wasm/G.wasm.1: 200 more than {len(wasm_body)} bytes, listed {10 ** 9}', KWSUM: 'at least'}, None,
               'a part listed larger than the whole .wasm, and longer than it, is read only to the .wasm\'s listed size and one byte'))
    cases += (({'sw': 'off'}, off_list, {}, {}, {}, (KJS, 'G/Binaries/Wasm/G.js: 200 text/javascript'),
               'under the kill switch a Development stage passes: the page names G/Binaries/Wasm/G.js, which is there'),
              ({'sw': 'off'}, off_list, shipping, {}, {}, (KJS, 'G/Binaries/Wasm/G-Wasm-Shipping.js: 200'),
               'under the kill switch a Shipping stage passes: the page asks the host and finds <Game>-Wasm-Shipping.js'),
              ({'sw': 'off'}, off_list, {'G/Binaries/Wasm/G.js': None}, {}, {KJS: 'UE-412638'}, None,
               'under the kill switch a stage with no game script fails on <Game>.js, naming UE-412638'),
              ([wasm_entry(), pak_entry], None, shipping, {}, {}, (KJS, 'G/Binaries/Wasm/G-Wasm-Shipping.js: 200'),
               'a list that names no script makes the page ask the host: a Shipping stage passes there too'),
              ([wasm_entry(), shipping_listed, pak_entry], None, shipping, {}, {}, (KJS, 'G/Binaries/Wasm/G-Wasm-Shipping.js: 200'),
               'a list that names the Shipping script makes the page load that one, which passes'),
              ([wasm_entry(), shipping_listed, pak_entry], None, shipping, {}, {}, ('the listed game script hashes', f'listed {sha(ship)}'),
               'a listed script that hashes to its listed sha1 passes the hash check'),
              ([wasm_entry(), dict(shipping_listed, sha1=sha(b'old')), pak_entry], None, shipping, {},
               {'the listed game script hashes': f'sha1 {sha(ship)}, listed {sha(b"old")}'}, None,
               'a stale listed script (another sha1 than listed) fails by name'),
              ([wasm_entry(), {k: v for k, v in shipping_listed.items() if k != 'sha1'}, pak_entry], None, shipping, {}, {},
               (KJS, 'G/Binaries/Wasm/G-Wasm-Shipping.js: 200'), 'a listed script without a sha1 is not hashed, as before'),
              ([wasm_entry(), script_entry, pak_entry], None, {}, {'coded': {'/G.js': 'gzip'}}, {},
               ('the listed game script hashes', f'sha1 {sha(b"//")}, listed {sha(b"//")}'),
               'a listed script served gzip is hashed on its decoded bytes and passes'),
              ([wasm_entry(), script_entry, pak_entry], None, {}, {'coded': {'/G.js': 'br'}}, {},
               (KJS, 'contents not hashed (served with Content-Encoding: br, not offered)'),
               'a listed script served br although webdoctor offered only gzip, deflate is not hashed, with a note (never a failure)'),
              ([wasm_entry(), dict(script_entry, br=2), pak_entry], None, {}, {'coded': {'/G.js': 'stale-br-stub-if-asked'}},
               {'the game script\'s br copy matches': 'a stale stored .br, which browsers get'}, None,
               'a static host (its plain answer uncoded) with a stale stored .br of the script fails by name, naming both lengths'),
              ([wasm_entry(), dict(script_entry, br=2), pak_entry], None, {}, {'coded': {'/G.js': 'gzip-or-stale-br'}}, {},
               ('the game script\'s br copy matches', 'a note only: the GET offering gzip and deflate came back gzip'),
               'a host that compresses on the fly (its plain answer gzip) whose br copy differs is a note'),
              ([wasm_entry(), dict(script_entry, br=len(zlib.compress(b'//'))), pak_entry], None, {}, {'coded': {'/G.js': 'br-stub-if-asked'}}, {},
               ('the game script\'s br copy matches', f'listed br {len(zlib.compress(b"//"))}'),
               'a script whose .br sibling has the listed br size passes the note check; the plain file is hashed'),
              ([{'url': W, 'size': len(wasm_body), 'sha1': sha(wasm_body), 'br': 10}, script_entry, pak_entry], None, {},
               {'coded': {'/G.wasm': 'br-if-asked'}}, {'the .wasm\'s br copy matches': f'served br with more than 10 bytes, listed br 10'},
               None, 'a static host with a stale stored .br of the whole .wasm fails by name'),
              ([wasm_entry(), script_entry, pak_entry], None, {}, {'other': {'acao': '*', 'br': True}}, {},
               (KJS, 'judged from its headers only'),
               'a script on another origin served br (not offered) passes on its headers (CORS for the page), with a note'),
              ([wasm_entry(), script_entry, pak_entry], None, {}, {'other': {'br': True}}, {KJS: 'by neither route'}, None,
               'a script on another origin served br (not offered) fails without CORS: neither route can work'),
              ({'sw': 'off'}, off_list, {}, {}, {}, ('the whole-file .wasm GET is complete', f'{len(wasm_body)} bytes'),
               'under the kill switch a Development stage passes with the .wasm its glue asks for (G/Binaries/Wasm/G.wasm, at its URL)'),
              ({'sw': 'off'}, off_list, {W: None}, {}, {'the .wasm is served as application/wasm': 'answered 404',
                                                        'the .wasm is on the page': 'answered 404', 'the whole-file .wasm GET is complete': 'answered 404'}, None,
               'under the kill switch a stage without the .wasm its glue asks for fails'),
              ({'sw': 'off'}, off_list, {'G/Binaries/Wasm/G.js': b'locateFile("G-other.wasm")', 'G/Binaries/Wasm/G-other.wasm': wasm_body, W: None}, {}, {},
               ('the whole-file .wasm GET is complete', f'{len(wasm_body)} bytes'),
               'the .wasm is the name the glue passes to locateFile (G-other.wasm), not the script\'s'),
              ([wasm_entry(), pak_entry], None, {W + '.0': wasm_body[:cut] + b'xxxxx'}, {},
               {KWP: f'=part 0 G/Binaries/Wasm/G.wasm.0: 200 more than {cut} bytes, listed {cut}', KWSUM: 'at least'}, None,
               'a part longer than listed does not shrink the next part\'s cap: only part 0 is named'),
              ([noisy, pak_entry], None, {W + '.0': noise[:nh], W + '.1': noise[nh:]}, {'coded': {'/G.wasm.0': 'gzip', '/G.wasm.1': 'gzip'}}, {},
               (KHASH, f'sha1 {sha(noise)}, listed {sha(noise)}'),
               'incompressible .wasm parts served gzip (larger on the wire than listed) pass: the cap counts decoded bytes'),
              ([noisy, pak_entry], None, {W + '.0': noise[:nh], W + '.1': noise[nh:]}, {'coded': {'/G.wasm.0': 'deflate,gzip', '/G.wasm.1': 'deflate,gzip'}}, {},
               (KHASH, f'sha1 {sha(noise)}, listed {sha(noise)}'),
               'pins the body\'s cap on the last layer only: incompressible .wasm parts served deflate, gzip pass (the coded layer under '
               'the body is longer than the body)'),
              ([noisy, pak_entry], None, {W + '.0': noise[:nh], W + '.1': noise[nh:]}, {'coded': {'/G.wasm.0': 'gzip,gzip', '/G.wasm.1': 'gzip,gzip'}}, {},
               (KHASH, f'sha1 {sha(noise)}, listed {sha(noise)}'),
               'pins the body\'s cap on the last layer only: incompressible .wasm parts served gzip, gzip pass'),
              ([noisy, pak_entry], None, {W + '.0': noise[:nh], W + '.1': noise[nh:]}, {'coded': {'/G.wasm.0': 'gzip,deflate', '/G.wasm.1': 'gzip,deflate'}}, {},
               (KHASH, f'sha1 {sha(noise)}, listed {sha(noise)}'),
               'pins the body\'s cap on the last layer only, for deflate as the earlier layer: incompressible .wasm parts served gzip, deflate pass'),
              ([noisy, pak_entry], None, {W + '.0': noise[:nh], W + '.1': noise[nh:]}, {'coded': {'/G.wasm.1': 'bomb-layer1'}},
               {KWP: f"part 1 G/Binaries/Wasm/G.wasm.1: 200 more than {len(noise) - nh} bytes (its coded stream is longer than webdoctor's bound "
                     f"({2 * (len(noise) - nh + 1) + (1 << 20)} bytes: Content-Encoding deflate, gzip, layer 1 of 2 decoded, gzip))",
                KWSUM: 'at least'}, None,
               'pins one outcome at coded_bound(): a gzip layer under deflate that decodes past the bound stops there, the part is '
               'longer than it may be and cut, as at the wire\'s bound'),
              ([noisy, pak_entry], None, {W + '.0': noise[:nh], W + '.1': noise[nh:]}, {'coded': {'/G.wasm.1': 'bomb-deflate-layer1'}},
               {KWP: f"part 1 G/Binaries/Wasm/G.wasm.1: 200 more than {len(noise) - nh} bytes (its coded stream is longer than webdoctor's bound "
                     f"({2 * (len(noise) - nh + 1) + (1 << 20)} bytes: Content-Encoding gzip, deflate, layer 1 of 2 decoded, deflate))",
                KWSUM: 'at least'}, None,
               'pins one outcome at coded_bound(), for deflate as the earlier layer: a deflate layer under gzip that decodes past the '
               'bound stops there and the part is cut'),
              ([noisy, pak_entry], None, {W + '.0': noise[:nh], W + '.1': noise[nh:]}, {'coded': {'/G.wasm.1': 'wire-past-bound'}},
               {KWP: f"part 1 G/Binaries/Wasm/G.wasm.1: 200 more than {len(noise) - nh} bytes (its bytes on the wire are longer than "
                     f"webdoctor's bound ({2 * (len(noise) - nh + 1) + (1 << 20)} bytes))",
                KWSUM: 'at least'}, None,
               'pins one outcome at coded_bound(), on the wire: a part whose bytes on the wire run past the bound stops there, the '
               'same size failure, cut part and "at least" sum as a stop in an earlier layer'),
              ([noisy, pak_entry], None, {W + '.0': noise[:nh], W + '.1': noise[nh:]}, {'coded': {'/G.wasm.1': 'bomb-layer2'}},
               {KWP: f'more than {len(noise) - nh} bytes', KWSUM: 'at least'}, None,
               'a part whose body under deflate, gzip decodes past its listed size (a bomb in the last layer) stops at the cap and fails by '
               'name (as on the previous code: a regression check, no rule of its own)'),
              ([wasm_entry(), pak_entry], None, {W + '.1': wasm_body[cut:] + bytes(5000)}, {'coded': {'/G.wasm.1': 'gzip'}},
               {KWP: f'more than {len(wasm_body) - cut} bytes', KWSUM: 'at least'}, None,
               'a part served gzip whose decoded bytes are longer than listed fails by name'),
              ([wasm_entry(), dict(script_entry, sha1=sha(b'old')), pak_entry], None, {}, {'coded': {'/G.js': 'gzip'}},
               {'the listed game script hashes': f'sha1 {sha(b"//")}, listed {sha(b"old")}'}, None,
               'a stale listed script served gzip fails by name'),
              # UE-413193: a gzip body of several members is judged on its first member, the bytes browsers hand the page
              ([wasm_entry(), script_entry, pak_entry], None, {}, {'coded': {'/G.js': 'gzip2'}},
               {'the listed game script hashes': f'sha1 {sha(b"/")}, listed {sha(b"//")}; 21 coded bytes follow the first gzip member'}, None,
               'a listed script served as two gzip members fails its sha1 on the first member, which browsers hand the page, naming why'),
              ([wasm_entry(), script_entry, pak_entry], None, {}, {'coded': {'/G.js': 'gzip+member'}}, {},
               (KJS, "a note only: the listed size or sha1 matches the first member, which Chromium and Firefox hand the page (Safari's"),
               'a listed script whose first gzip member is the whole script passes, with a note on the member after it'),
              ({'sw': 'off'}, off_list, {}, {'coded': {'/G.js': 'gzip2'}},
               {KJS: 'no listed size or sha1 judges it, so webdoctor cannot show that the first member is the whole file'}, None,
               'an unlisted script (the kill switch) served as two gzip members fails by itself: nothing judges its first member'),
              ([wasm_entry(), pak_entry], None, {}, {'coded': {'/G.wasm.1': 'gzip2'}},
               {KWP: f'part 1 G/Binaries/Wasm/G.wasm.1: 200 {(len(wasm_body) - cut) // 2} bytes, listed {len(wasm_body) - cut} '
                     'Content-Encoding=gzip (',
                KWSUM: f'{cut + (len(wasm_body) - cut) // 2} bytes, listed {len(wasm_body)}; part 1: ',
                KHASH: 'coded bytes follow the first gzip member'}, None,
               'a .wasm part of two gzip members is judged on its first member only: its size, the sum and the hash fail, naming why '
               '(the bytes after the first member are never decoded, so no cap is reached across members)'),
              ([wasm_entry(), pak_entry], None, {}, {'coded': {'/G.wasm.1': 'gzip+member'}}, {},
               (KWP, 'part 1: 24 coded bytes follow the first gzip member, and Chromium and Firefox drop them; a note only'),
               'a .wasm part whose first gzip member matches its listed size and the joined sha1 passes, with a note'),
              ({'sw': 'off'}, off_list, {}, {'coded': {'/G.wasm': 'gzip2'}},
               {'the whole-file .wasm GET is complete': 'no listed size or sha1 judges it'}, None,
               'an unlisted whole .wasm (the kill switch) served as two gzip members fails by itself'),
              ([wasm_entry(parts=drop), pak_entry], None, {}, {'coded': {'/G.wasm': 'gzip2'}},
               {'the whole-file .wasm GET is complete': f'{len(wasm_body) // 2} bytes, expected {len(wasm_body)}; contents not hashed; '}, None,
               'a listed whole .wasm served as two gzip members fails its size on the first member, naming why'),
              ([wasm_entry(parts=drop), pak_entry], None, {}, {'coded': {'/G.wasm': 'gzip+member'}}, {},
               ('the whole-file .wasm GET is complete', "(Safari's decoder was not checked)"),
               'a listed whole .wasm whose first gzip member has the listed size passes, with a note'),
              ([wasm_entry(parts=[{'url': W + '.0', 'sha1': sha(wasm_body[:cut])}, {'url': W + '.1', 'sha1': sha(wasm_body[cut:])}]), pak_entry],
               None, {W + '.0': wasm_body[:cut] + bytes(100)}, {'coded': {'/G.wasm.0': 'br'}}, {},
               (KWP, 'the caps of unlisted parts after part 0 are the file\'s listed size'),
               'an unlisted part in a coding not offered adds no wire length to the next unlisted part\'s cap (a note, no failure)'),
              ([wasm_entry(), script_entry, pak_entry], None, {}, {'coded': {'/G.js': 'bad-gzip'}}, {KJS: 'does not decode as Content-Encoding: gzip'},
               None, 'a script whose body does not decode as its stated gzip fails by name (the browser fails it too)'),
              ([wasm_entry(), pak_entry], None, {}, {'coded': {'/G.wasm.1': 'gzip'}}, {}, (KHASH, f'sha1 {sha(wasm_body)}, listed {sha(wasm_body)}'),
               'a .wasm part served gzip (the data cache\'s fetch() decodes it) is sized and hashed on its decoded bytes and passes'),
              ([wasm_entry(), pak_entry], None, {}, {'coded': {'/G.wasm.1': 'br'}}, {}, (KWSUM, 'not judged: part 1: contents not hashed (served with Content-Encoding: br, not offered)'),
               'a .wasm part served br is not hashed or summed, with a note (never a failure)'),
              ([wasm_entry(parts=[{'url': W + '.0', 'sha1': sha(wasm_body[:cut])}, {'url': W + '.1', 'sha1': sha(wasm_body[cut:])}]), pak_entry],
               None, {}, {'coded': {'/G.wasm.0': 'gzip2', '/G.wasm.1': 'br'}}, {KWSUM: 'no listed size or sha1 judges it'}, None,
               'an unlisted part served as two gzip members fails when another part\'s coding leaves the sum and the hash unjudged'),
              ([wasm_entry(), pak_entry], None, {}, {'other': {'acao': '*'}, 'to_other': ('/wasm-cache.json',)}, {}, (KLIST, '2 entries'),
               'wasm-cache.json redirected to another origin that allows the page passes (the page\'s fetch() reads it)'),
              ([wasm_entry(), pak_entry], None, {}, {'other': {}, 'to_other': ('/wasm-cache.json',)},
               {KLIST: 'without Access-Control-Allow-Origin for the page'}, None,
               'wasm-cache.json redirected to another origin without CORS fails (the page\'s fetch() cannot read it)'),
              ([wasm_entry(), pak_entry], None, {}, {'other': {'acao': '*'}, 'to_other': ('/wasm-manifest.json',)}, {}, (KMAN, '1 entries'),
               'wasm-manifest.json redirected to another origin that allows the page passes'),
              ([wasm_entry(), pak_entry], None, {}, {'other': {}, 'to_other': ('/wasm-manifest.json',)},
               {KMAN: 'without Access-Control-Allow-Origin for the page'}, None,
               'wasm-manifest.json redirected to another origin without CORS fails (the page\'s fetch() cannot read it)'),
              ([wasm_entry(), split_entry, pak_entry], None, {S + '.1': stale}, {}, {}, (KSP, 'part contents not hashed'),
               'a container part of the right size with other bytes passes by default, noted "part contents not hashed"'),
              ([wasm_entry(), split_entry, pak_entry], None, {S + '.1': stale}, {'hash_containers': True},
               {KSH: f'sha1 {sha(big[:half] + stale)}, listed {sha(big)}'}, None,
               'with --hash-containers that container fails by name: its joined parts do not hash to its sha1'),
              ([wasm_entry(), split_entry, pak_entry], None, {}, {'hash_containers': True}, {},
               (KSH, f'sha1 {sha(big)}, listed {sha(big)}'), 'with --hash-containers a container with the right parts passes'))
    for listing, manifest, changed, options, want, must_pass, what in cases:
        asked.clear()
        hashing = options.pop('hash_containers', False)
        other_options = options.pop('other', None)

        with tempfile.TemporaryDirectory() as d:
            for page, text in (('index.html', '<html><head><meta name="ue-project" content="G"><meta name="ue-game" content="%UE_GAME%"></head></html>'),
                               ('sw.js', '//')):
                with open(os.path.join(d, page), 'w') as f:
                    f.write(text)
            for url, data in dict(stage_files, **changed).items():
                if data is None:
                    continue
                os.makedirs(os.path.join(d, *url.split('/')[:-1]), exist_ok=True)
                with open(os.path.join(d, *url.split('/')), 'wb') as f:
                    f.write(data)
            write_lists(d, listing, manifest)
            srv = other = None
            try:
                other = serve(script_host(d, **other_options)) if other_options is not None else None
                srv = serve(host(d, script_to=other and f'http://127.0.0.1:{other.server_address[1]}', **options))
                r = doctor(f'http://127.0.0.1:{srv.server_address[1]}/', hash_containers=hashing)
            except Exception as e:
                r = {'checks': [{'pass': False, 'check': 'the case raised', 'detail': repr(e)}]}
            finally:
                for x in (srv, other):
                    if x:
                        x.stop()
        failed = [c for c in r['checks'] if not c['pass']]
        hit = len(failed) == len(want) and all(any(k in c['check'] and ((words[1:] == c['detail']) if words.startswith('=') else words in c['detail'])
                                                   for c in failed) for k, words in want.items())   # '=': the whole detail
        if must_pass:
            hit &= any(must_pass[0] in c['check'] and c['pass'] and must_pass[1] in c['detail'] for c in r['checks'])
        # (a page that cannot read wasm-cache.json has no list, so its glue asks for the .wasm itself)
        listed_parts = [e['url'] for e in listing if isinstance(e, dict) and e.get('parts')] if isinstance(listing, list) and KLIST not in want else []
        hit &= not any(a.split('?')[0] == '/' + u for a in asked for u in listed_parts)   # an entry listed with parts is never asked for itself
        ok &= hit
        print(('pass ' if hit else 'FAIL ') + what + ('' if hit else f' ({[(c["check"], c["detail"]) for c in failed]})'))
    return ok


def gzip_members_test():
    """gunzip() and decode_body() on a gzip body of several members (UE-413193): browsers decode the first member only and
    drop the bytes after it, so webdoctor judges that member and names the bytes it dropped; a body of one member decodes
    whole with nothing dropped."""
    ok = True
    one, two = b'first half ' * 300, b'second half ' * 300
    multi = gzip.compress(one) + gzip.compress(two)
    cases = (
        (gunzip(gzip.compress(one + two)), (one + two, 0), 'a gzip body of one member decodes whole, nothing after it'),
        (gunzip(multi), (one, len(gzip.compress(two))), 'a gzip body of two members decodes to its first member, the second counted, not decoded'),
        (gunzip(multi, len(one) - 1), (one[:len(one)], 0), 'the cap stops a first member longer than it, as before'),
        (gunzip(gzip.compress(one) + gzip.compress(b'') * 100000)[1], 20 * 100000,
         '100000 more members are counted and never decoded'),
        (decode_body(gzip.compress(one + two), {'content-encoding': 'gzip'}), (one + two, '', ''), 'decode_body(): one member, no note'),
        (decode_body(multi, {'content-encoding': 'gzip'})[0::2], (one, EXTRA), 'decode_body(): two members give the first one and EXTRA'),
        (decode_body(multi, {'content-encoding': 'gzip'})[1], f'{len(gzip.compress(two))} coded bytes follow the first gzip member, '
         'and Chromium and Firefox drop them', 'decode_body(): the reason names the bytes dropped'),
        (decode_body(zlib.compress(multi), {'content-encoding': 'gzip, deflate'})[0::2], (one, EXTRA),
         'decode_body(): a gzip layer under deflate is read to its first member too'),
    )
    for got, want, what in cases:
        hit = got == want
        ok &= hit
        print(('pass ' if hit else 'FAIL ') + what + ('' if hit else f' (got {str(got)[:200]})'))
    return ok


def page_rules_test():
    """The page rules webdoctor copies, tied to the shipped template (../../Template): when one of these lines changes,
    the copy named beside it must be checked again."""
    template = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'Template')
    rules = (('sw.js', 'if (e.url && e.sha1) map.set(', 'indexed()'),
             ('sw.js', 'if (!entry.parts) return fetch(key', 'split()'),
             ('sw.js', "await fetch(new URL(part.url, scope).href + '?v=' + part.sha1, stoppable({ cache: 'no-store' }));", 'part_url()'),
             ('sw.js', 'if (!response.ok) return response;', 'through_parts(): a part that does not answer stops the join'),
             ('sw.js', 'if (entry.size && blob.size !== entry.size) {', 'listed_size()'),
             ('sw.js', 'if (!sha1 || !/^[0-9a-f]{40}$/i.test(sha1)) return null;', 'through_parts(), sha1_of(): a sha1 that is not 40 hex digits is not compared (sha1Of(): a container, or any file listed so)'),
             ('sw.js', "const hasher = isCode(url) && /^[0-9a-f]{40}$/i.test(entry.sha1 || '') ? new Sha1() : null;",
              'through_parts(), doctor(): the hash of a code file, fill()\'s hasher gate'),
             ('sw.js', 'const isCode = (url) => /\\/Binaries\\/Wasm\\/[^/]+\\.(?:js|wasm)$/.test(url);',
              'through_parts(), doctor(): which files are code (isCode())'),
             ('sw.js', "if (!isCode(url) || !/^[0-9a-f]{40}$/i.test(entry.sha1 || '') || entry.size > MAX_CACHED_FILE_BYTES) return Promise.resolve(false);",
              'through_parts(), doctor(): a code file the worker reads without storing it (uncachedCode()\'s gate)'),
             ('sw.js', 'if (got !== null && got !== entry.sha1.toLowerCase()) throw',
              'through_parts(), sha1_of(): a sha1 that sha1Of() gives null for is not compared (the .wasm\'s default verdict too)'),
             ('sw.js', "const { parts, got, aborted } = await fetchHashed(key, url, entry, 'reload');",
              'doctor(), through_parts(): a code file that differs is fetched once more (refetchCode())'),
             ('sw.js', "mismatch(key, 'code', url, entry, shown);",
              'doctor(), through_parts(): a code file that still differs is reported to the page (refetchCode())'),
             ('wasm-loader.js', "  if (m.kind === 'code') { codeStopped = true; failKind('mismatch', mismatchText(m)); return; }",
              'doctor(), through_parts(): the page stops on a code file that differs (onMismatch())'),
             ('wasm-loader.js', "        response = await fetch(scriptUrl, { cache: 'reload' });",
              'doctor(): the listed game script that differs is fetched once more (the page\'s own check)'),
             ('sw.js', 'const differs = (got, entry) => (!!entry.size && got.size !== entry.size) || got.sha1 !== String(entry.sha1).toLowerCase();',
              'through_parts(), doctor(), listed_size(): a code file that differs in size or sha1, differs()'),
             ('sw.js', '(Array.isArray(list) ? keepList(list) : killSwitch(list))', 'doctor(): the kill switch'),
             ('wasm-loader.js', "if (!Array.isArray(files)) { swOff = !!(files && files.sw === 'off'); files = []; }", 'doctor(): the kill switch'),
             ('wasm-loader.js', 'const splitLate = splitFiles.find((f) => f.late);', 'through_parts(): a late file in parts'),
             ('wasm-loader.js', "if (pageMeta('ue-sw-isolation') === '1' && !window.crossOriginIsolated && 'serviceWorker' in navigator && query.get('sw') !== '0') {",
              'doctor(): a page opened with ?sw=0 registers no isolating worker (UE-412184)'),
             ('sw.js', "return path === scope || path === scope + 'index.html';", 'doctor(): the two page paths the worker isolates (isGamePage(), UE-412184)'),
             ('sw.js', 'const MAX_CACHED_FILE_BYTES = 1024 * 1024 * 1024;', 'DATA_CACHE_MAX_BYTES'),
             ('sw.js', "if (cacheable(href, entry) && await fits(entry.size)) await fill(href, entry);", 'through_parts(): over the limit'),
             ('wasm-loader.js', "files = await (await fetch('wasm-cache.json', { cache: 'no-cache' })).json();", 'doctor(): wasm-cache.json (CORS)'),
             ('sw.js', "manifestPromise = fetch(new URL('wasm-cache.json', self.registration.scope), { cache: 'no-cache' })", 'doctor(): wasm-cache.json (CORS)'),
             ('wasm-loader.js', "manifest = await (await fetch('wasm-manifest.json', { cache: 'no-cache' })).json();",
              'doctor(): wasm-manifest.json'),
             ('wasm-loader.js', "const project = pageMeta('ue-project');", 'doctor(): the game script'),
             ('wasm-loader.js', "if (!project || project.includes('%')) {", 'doctor(): the game script'),
             ('wasm-loader.js', "const game = gameMeta && !gameMeta.startsWith('%') ? gameMeta : project;", 'doctor(): the game script'),
             ('wasm-loader.js', """  const listed = files.find(f => f.url.startsWith(project + '/Binaries/Wasm/') && scriptName.test(f.url.split('/').pop()));""",
              'doctor(): the listed game script'),
             ('wasm-loader.js', "for (const config of listed ? [] : ['', 'Shipping', 'Test', 'DebugGame']) {",
              'doctor(): the kill-switch script (UE-412638)'),
             ('wasm-loader.js', "const status = await Promise.race([fetch(url, { method: 'HEAD', cache: 'no-cache' }).then((r) => (r.ok ? 200 : r.status), () => 0), probeWait()]);",
              'doctor(): the kill-switch script (UE-412638)'),
             ('wasm-loader.js', '  script.src = scriptUrl;', 'doctor(): the script by URL (no CORS)'),
             ('wasm-loader.js', '      let response = await fetch(scriptUrl);', 'doctor(): the script fetched (CORS)'),
             ('wasm-loader.js', "  if (!listed || !/^[0-9a-f]{40}$/i.test(listed.sha1 || '') || !(window.crypto && crypto.subtle)) return null;",
              'doctor(): the listed game script hashes (the page\'s own check, bodyDiffers())'),
             ('wasm-loader.js', '  return sha1 === listed.sha1.toLowerCase() && (!listed.size || bytes.byteLength === listed.size) ? null : { size: bytes.byteLength, sha1 };',
              'doctor(): the listed game script hashes (the page\'s own check, bodyDiffers())'),
             ('wasm-loader.js', """      const readsBlob = /Module\\[["']mainScriptUrlOrBlob["']\\]|Module\\.mainScriptUrlOrBlob\\b/.test(text)""",
              'doctor(): when the page loads the script from its Blob'),
             ('wasm-loader.js', "        script.src = window.Module.mainScriptUrlOrBlob = URL.createObjectURL(new Blob([text], { type: 'text/javascript' }));",
              'doctor(): the script from its Blob'))
    texts, missing = {}, []
    for name, line, copy in rules:
        if name not in texts:
            try:
                with open(os.path.join(template, name), encoding='utf-8') as f:
                    texts[name] = f.read()
            except OSError as e:
                texts[name] = ''
                missing.append(f'{name}: {e}')
        if texts[name] and line not in texts[name]:
            missing.append(f'{name} no longer has {line!r} ({copy})')
    print(('pass ' if not missing else 'FAIL ') + 'the page rules webdoctor copies are still the template\'s' + (f' ({missing})' if missing else ''))
    return not missing


def page_url_test():
    """The page is the URL players open (UE-412184): a host that answers the folder URL differently from <base>index.html
    is judged by what it serves for the folder URL, as given (its query included) and after redirects, with every later
    URL in the folder that page resolves against. Each case names checks that must fail (words their detail holds) and
    whether no other check may fail; the browser outcome each case models is in its description."""
    ok = True
    iso, same = 'the page is cross-origin isolated', '<folder>index.html serves the same page'
    sw_check, script_check = 'sw.js is served as JavaScript', 'the game script the page names'
    lists = ('wasm-cache.json lists', 'wasm-manifest.json lists')

    def stage(root, meta='0'):
        os.makedirs(os.path.join(root, 'G', 'Binaries', 'Wasm'), exist_ok=True)
        os.makedirs(os.path.join(root, 'G', 'Content', 'Paks'), exist_ok=True)
        for name in ('index.html', 'game.html'):
            with open(os.path.join(root, name), 'w') as f:
                f.write(f'<html><head><meta name="ue-project" content="G"><meta name="ue-sw-isolation" content="{meta}"></head></html>')
        with open(os.path.join(root, 'sw.js'), 'w') as f:
            f.write('//')
        with open(os.path.join(root, 'G', 'Binaries', 'Wasm', 'G.js'), 'w') as f:
            f.write('//')
        with open(os.path.join(root, 'G', 'Binaries', 'Wasm', 'G.wasm'), 'wb') as f:
            f.write(b'\0asm' + b'\1' * 5000)
        with open(os.path.join(root, 'G', 'Content', 'Paks', 'p.ucas'), 'wb') as f:
            f.write(bytes(range(256)) * 20)
        write_lists(root, [{'url': 'G/Binaries/Wasm/G.wasm', 'size': 5004}, {'url': 'G/Content/Paks/p.ucas', 'size': 5120}])

    def host(headers_on=lambda path: True, special=None):
        # a host that sends COOP/COEP on the paths headers_on() picks (CORP and no-cache on all), and lets special(self,
        # path) answer a request itself (True when it did)
        def make(root):
            class S(make_handler(root, True)):
                def end_headers(self):
                    if headers_on(self.path.split('?')[0]):
                        self.send_header('Cross-Origin-Opener-Policy', 'same-origin')
                        self.send_header('Cross-Origin-Embedder-Policy', 'require-corp')
                    self.send_header('Cross-Origin-Resource-Policy', 'cross-origin')
                    self.send_header('Cache-Control', 'no-cache')
                    http.server.SimpleHTTPRequestHandler.end_headers(self)

                def answer(self, code, body=b'', location=None):
                    self.send_response(code)
                    if location:
                        self.send_header('Location', location)
                    self.send_header('Content-Type', 'text/html')
                    self.send_header('Content-Length', str(len(body)))
                    self.end_headers()
                    self.wfile.write(body)
                    return True

                def do_GET(self):
                    if special and special(self, self.path.split('?')[0]):
                        return
                    return super().do_GET()
            return S
        return make

    game = b'<html><head><meta name="ue-project" content="G"><meta name="ue-sw-isolation" content="0"></head></html>'
    fallback = host(special=lambda h, path: path == '/' and h.answer(200, b'<html><head><title>Our site</title></head></html>'))
    no_slash = host(special=lambda h, path: path == '/v2' and h.answer(200, game))
    nonce = host(special=lambda h, path: path in ('/', '/index.html') and h.answer(
        200, game.replace(b'</head>', f'<meta name="csp-nonce" content="{os.urandom(8).hex()}"></head>'.encode())))
    query_index = host(special=lambda h, path: h.path == '/index.html' and h.answer(200, game.replace(b'content="G"', b'content="H"', 1)))
    based = host(special=lambda h, path: path in ('/game/', '/game/index.html') and h.answer(
        200, game.replace(b'<head>', b'<head><base href="/assets/">')))
    other_project = host(special=lambda h, path: path == '/' and h.answer(200, game.replace(b'content="G"', b'content="H"', 1)))
    # (description, host, stage folder, ue-sw-isolation, URL path, {check: words its detail holds} that must fail, exact)
    cases = (
        ('a folder URL that serves a site-wide fallback page fails (players get no game), though index.html is the game page',
         fallback, '', '0', '/', {same: 'ue-* metas differ', script_check: 'names no project'}, True),
        ('a folder URL sent without COOP/COEP fails isolation, though index.html has them (players are not isolated)',
         host(headers_on=lambda path: path != '/'), '', '0', '/', {iso: 'COOP=None'}, True),
        ('a folder URL with COOP/COEP passes, though index.html lacks them (players open the folder URL)',
         host(headers_on=lambda path: path != '/index.html'), '', '0', '/', {}, True),
        ('a folder without its slash served without a redirect fails: the page resolves its files against the parent folder',
         no_slash, 'v2', '0', '/v2', {same: 'no trailing slash', sw_check: '404', lists[0]: '404', lists[1]: '404', script_check: '404'}, True),
        ('a folder without its slash that the host redirects to the folder passes', host(), 'v2', '0', '/v2', {}, True),
        ('?sw=0 on a page with ue-sw-isolation 1 and no COOP/COEP fails isolation: the page registers no service worker',
         host(headers_on=lambda path: False), '', '1', '/?sw=0', {iso: '?sw=0'}, True),
        ('?sw=0 on a host that sends COOP/COEP passes (the host isolates the page)', host(), '', '1', '/?sw=0', {}, True),
        ('the same page without ?sw=0 passes on the service worker route', host(headers_on=lambda path: False), '', '1', '/', {}, True),
        ('a page built per request (a nonce: other bytes on every request) is the same page by its ue-* metas',
         nonce, '', '0', '/', {}, True),
        ('a folder URL whose page names another project than index.html fails the same-page check, and its game script is that project\'s',
         other_project, '', '0', '/', {same: "ue-project='H' vs 'G'", script_check: 'H/Binaries/Wasm/H.js'}, True),
        ('index.html given directly is the page, and its folder the stage', host(), 'v2', '0', '/v2/index.html', {}, True),
        ('index.html given with a query is compared with index.html without it (a host may answer the two differently)',
         query_index, '', '0', '/index.html?variant=A', {same: "ue-project='G' vs 'H'"}, False),
        ('a page with <base href> takes its files from that folder (fetch() resolves against it): missing there, they fail',
         based, 'game', '0', '/game/', {lists[0]: '404', lists[1]: '404', sw_check: '/assets/sw.js'}, False),
        ('another page name with ue-sw-isolation 1 and no COOP/COEP fails isolation: the worker isolates only <scope> and <scope>index.html',
         host(headers_on=lambda path: False), 'v2', '1', '/v2/game.html', {iso: 'isolates only'}, True),
        ('a page URL that answers 404 fails, the stage taken in the given folder (index.html there is named)',
         host(), 'v2', '0', '/v2/missing.html', {'the page players open is served': '404', same: 'not a 200 HTML page', iso: '404',
                                               'not cached as immutable': '404', script_check: 'names no project'}, True),
    )
    for what, make, folder, meta, path, want, exact in cases:
        with tempfile.TemporaryDirectory() as root:
            stage(os.path.join(root, folder) if folder else root, meta)
            srv = None
            try:
                srv = serve(make(root))
                r = doctor(f'http://127.0.0.1:{srv.server_address[1]}{path}')
            except Exception as e:
                r = {'checks': [{'pass': False, 'check': 'doctor() raised', 'detail': repr(e)}]}
            finally:
                if srv:
                    srv.stop()
        failed = [c for c in r['checks'] if not c['pass']]
        hit = all(any(k in c['check'] and words in c['detail'] for c in failed) for k, words in want.items()) and \
            (not exact or len(failed) == len(want))
        if hit and folder and path.startswith('/v2/'):
            hit = r.get('base', '').endswith('/v2/')
        ok &= hit
        print(('pass ' if hit else 'FAIL ') + what + ('' if hit else f' ({[(c["check"], c["detail"]) for c in failed]}; base {r.get("base")})'))
    # anchor_of(): the folder a failed page URL is taken as
    table = {'https://h/v2': 'https://h/v2/', 'https://h/v2/': 'https://h/v2/', 'https://h/v2/index.html': 'https://h/v2/',
             'https://h/v2/index.html?sw=0': 'https://h/v2/', 'https://h': 'https://h/', 'https://h/v2?x=1': 'https://h/v2/'}
    wrong = {u: anchor_of(u) for u, want in table.items() if anchor_of(u) != want}
    ok &= not wrong
    print(('pass' if not wrong else 'FAIL') + ' a failed page URL is taken as its folder (a name with a dot: the folder it is in)' + (f' ({wrong})' if wrong else ''))
    return ok


def self_test():
    ok = page_rules_test()
    ok &= page_url_test()
    ok &= range_probe_test()
    ok &= gzip_members_test()
    ok &= wasm_parts_test()
    ok &= listing_test()
    ok &= browser_rules_test()
    ok &= isolation_test()
    with tempfile.TemporaryDirectory() as d:
        os.makedirs(os.path.join(d, 'G', 'Binaries', 'Wasm'))
        os.makedirs(os.path.join(d, 'G', 'Content', 'Paks'))
        write_page(d)
        open(os.path.join(d, 'sw.js'), 'w').write('//')
        open(os.path.join(d, 'G', 'Binaries', 'Wasm', 'G.wasm'), 'wb').write(b'\0asm' + b'\1' * 5000)
        open(os.path.join(d, 'G', 'Content', 'Paks', 'p.ucas'), 'wb').write(bytes(range(256)) * 20)
        write_lists(d, [{'url': 'G/Binaries/Wasm/G.wasm', 'size': 5004}, {'url': 'G/Content/Paks/p.ucas', 'size': 5120}])
        for good in (True, False):
            srv = serve(make_handler(d, good))
            r = doctor(f'http://127.0.0.1:{srv.server_address[1]}/')
            srv.stop()
            failed = [c['check'] for c in r['checks'] if not c['pass']]
            if good:
                ok &= not failed
                print(('pass' if not failed else 'FAIL') + ' a correct host passes every check' + (f' ({failed})' if failed else ''))
            else:
                want = ['cross-origin isolated', 'Range read answers 206']
                hit = all(any(w in f for f in failed) for w in want)
                ok &= hit
                print(('pass' if hit else 'FAIL') + ' a host without COOP/COEP that answers ranges with 200 fails those checks')
    print('all passed' if ok else 'FAILED')
    return 0 if ok else 1


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('base', nargs='?', help='the URL players open (the stage folder URL, page arguments included)')
    ap.add_argument('--json')
    ap.add_argument('--self-test', action='store_true')
    ap.add_argument('--hash-containers', action='store_true',
                    help="read a split container's parts whole and hash them against its sha1 (downloads the container)")
    a = ap.parse_args()
    if hasattr(sys.stdout, 'reconfigure'):   # a URL in a detail may not be encodable on the console
        sys.stdout.reconfigure(errors='backslashreplace')
    if a.self_test:
        return self_test()
    if not a.base:
        ap.print_usage()
        return 2
    r = doctor(a.base, hash_containers=a.hash_containers)
    for c in r['checks']:
        print(('pass ' if c['pass'] else 'FAIL ') + c['check'] + (f'  [{c["detail"]}]' if c['detail'] else ''))
    if a.json:
        with open(a.json, 'w', encoding='utf-8', newline='\n') as f:
            json.dump(r, f, indent=1)
    print('all passed' if r['pass'] else 'FAILED')
    return 0 if r['pass'] else 1


if __name__ == '__main__':
    sys.exit(main())
