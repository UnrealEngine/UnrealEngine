#!/usr/bin/env python3
# Copyright Epic Games, Inc. All Rights Reserved.
"""Does a host serve a Wasm stage the way the page and the engine need? Checks a served stage by URL:
  - index.html (the stage's page, <base>index.html after redirects): 200, text/html, not cached as immutable, and
    cross-origin isolated: a secure context (https, or http from a loopback host) with Cross-Origin-Opener-Policy
    same-origin and Cross-Origin-Embedder-Policy require-corp (or credentialless), sent by the host or, for a page with
    <meta name="ue-sw-isolation" content="1"> (the setting bInjectIsolationHeaders, for hosts that cannot send headers),
    added by its service worker: sw.js?isolate=1 served as JavaScript without a redirect, and wasm-cache.json not
    {"sw": "off"}. Both routes isolate a top-level page; a page shown in another site's iframe is isolated only when that
    site is
  - sw.js (sw.js?isolate=1 for such a page): a JavaScript type, without a redirect (the browser fetches a service worker
    script with redirect mode "error")
  - the game's .wasm: application/wasm; the page fetches it with CORS, so on the page's origin nothing more, on another
    origin (a redirect) Access-Control-Allow-Origin for the page; whole-file GET with Accept-Encoding br. A .wasm listed
    with "parts" (a host's per-file limit) is hosted only as its parts, which the page's data cache fetches in order and
    joins (sw.js fetchWhole()): each part answers 200 (with its own size when the listing gives one), on the page's
    origin or allowing the page, and the parts add up to the .wasm's listed size when it lists one
  - index.html is fetched in the given folder, following redirects as browsers do (308 included). When it ends on that
    folder's origin at <folder>/ or <folder>/index.html (the two paths sw.js isolates), it is judged with its final
    response, and every other URL is taken in the given folder. Any other final URL fails one check that names it, and
    the report ends there: another folder or origin is checked by running webdoctor on that folder, and another name in
    the folder cannot be judged (the game page must answer at <folder>/ or <folder>/index.html); COOP, COEP and Access-Control-Allow-Origin are judged
    as the browser reads them (every line of one name joined with ", "), and wasm-cache.json is decoded as the page's
    Response.json() decodes it (one leading UTF-8 BOM dropped)
  - a container (the first listed one of at least 4 MiB, else the largest), read as the engine reads it, with
    Accept-Encoding identity as browsers send with a Range: a 4 MiB range (its body read only on a 206), a 256 KiB range
    and a 1-byte range at offset 0 each answer 206 with the right Content-Range (its size after the slash included), the
    right number of bytes and no Content-Encoding (a compressed range breaks the engine's reads); an unaligned 64 KiB range
    inside it (IoStore reads start anywhere) answers 206 with that range and the file's bytes there; HEAD reports the
    listed size
  - a file the engine's fetch backend reads (a listed Content/Paks file that is not a .ucas, the first one smaller than two
    chunks if there is one): its first read, two chunks from byte 0 (1 MiB chunks, 256 KiB for a file listed "late"),
    answers its start: a 206 ending at the file's last byte when the file is shorter, or a 200 of the whole file (read
    to the range and one byte, judged on its length), never a 416 for a non-empty file (the engine would read it as empty)
  - a request that fails, is cut short or answers another status than the one asked for fails every check made from it,
    with the reason
  - a <dir>//<name> URL (the engine's fetch backend asks for it) answers like the normal one

    python webdoctor.py <base URL of the stage, e.g. https://game.example.com/v2/> [--json report.json]
    python webdoctor.py --self-test      (also runs the engine's ../web/serve.py as one of its correct hosts)

Read-only HTTP GET/HEAD requests; nothing is uploaded. Exit 0 when every check passes, 1 otherwise. Stdlib only.
"""
import argparse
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


def request(url, method='GET', headers=None, read=True, final_url=False, page=None):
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
        with OPENER.open(req, timeout=30) as r:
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


def folder_of(url):
    """The URL as a folder: its path ending in '/', without query or fragment."""
    p = urllib.parse.urlsplit(url)
    return urllib.parse.urlunsplit((p.scheme, p.netloc, p.path.rstrip('/') + '/', '', ''))


def doctor(base):
    base = folder_of(base)   # the stage's folder; a query or fragment in the given URL drops out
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

    s, h, page, page_url = request(base + 'index.html', final_url=True)
    r = (s, h, (200,))
    # The page is judged in the given folder when index.html ends on its origin at <folder>/ or <folder>/index.html, the
    # two paths sw.js isGamePage() isolates (a host that strips index.html ends on <folder>/). Any other final URL is one
    # failing check, and the report ends there: the checks below would judge a page players do not get
    asked = base + 'index.html'
    folder = urllib.parse.urlsplit(base).path or '/'
    final = urllib.parse.urlsplit(page_url).path or '/'
    if origin(page_url) != origin(base) or final not in (folder, folder + 'index.html'):
        elsewhere = urllib.parse.urljoin(page_url, '.')
        if origin(page_url) == origin(base) and (elsewhere == base or final.rstrip('/') + '/' == folder):
            hint = (f'webdoctor cannot judge a page served under another name: serve the game page at {base} or {asked}, '
                    'the only two paths the service worker route isolates')
        else:
            hint = f'run webdoctor on {elsewhere}'
        add(False, 'index.html answers at <folder>/ or <folder>/index.html', f'{asked} redirects to {page_url}: {hint}', r)
        return {'base': base, 'checks': out, 'pass': False}
    page_url = asked
    add(h.get('content-type', '').startswith('text/html'), 'index.html is served as text/html', f'{s} {h.get("content-type")}', r)
    # A page with this meta registers sw.js?isolate=1 (wasm-loader.js swUrl())
    metas, error = page_metas(page) if s == 200 else ({}, '')
    meta = metas.get('ue-sw-isolation') == '1'
    unreadable = f'; its HTML cannot be read past a point ({error})' if error and 'ue-sw-isolation' not in metas else ''
    sw_url = base + ('sw.js?isolate=1' if meta else 'sw.js')
    sw_s, sw_h, _, sw_final = request(sw_url, final_url=True)
    # The browser fetches a service worker script with redirect mode "error": a redirect fails its registration
    sw_moved = sw_final != sw_url
    sw_js = sw_s == 200 and ERROR not in sw_h and sw_h.get('content-type', '').split(';')[0].strip() in JS_TYPES and not sw_moved
    list_s, list_h, body = request(base + 'wasm-cache.json', page=page_url)
    files = []
    try:   # as the page's Response.json() reads it: UTF-8 (bad bytes replaced), one leading BOM dropped
        files = json.loads(body.decode('utf-8-sig', 'replace')) if list_s == 200 else []
    except Exception:
        files = []
    # Cross-origin isolation needs a secure context and COOP/COEP on the page, from the host or from the service worker
    # route: with ue-sw-isolation 1 the page registers sw.js?isolate=1, which adds COOP and COEP to the game page's
    # navigation (<base> and <base>index.html, sw.js isGamePage()) and its Worker scripts (sw.js isolated()), and reloads
    # once. The worker cannot register a script that redirects or is not JavaScript, and wasm-cache.json {"sw": "off"}
    # stops the page from registering it (swKilled())
    why_not = ''
    if meta and not isolated(h):
        why_not = (f'sw.js?isolate=1 redirects to {sw_final} (a service worker script cannot)' if sw_moved else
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
    add(secure and (isolated(h) or (meta and not why_not)), 'index.html is cross-origin isolated (COOP same-origin, COEP require-corp)', detail, r)
    add('immutable' not in h.get('cache-control', ''), 'index.html is not cached as immutable (a new deploy must be seen)', h.get('cache-control', ''), r)
    add(sw_js, 'sw.js is served as JavaScript, without a redirect', f'{sw_url}: {sw_s} {sw_h.get("content-type")}' +
        (f'; redirects to {sw_final} (a service worker script cannot)' if sw_moved else ''), (sw_s, sw_h, (200,)))
    add(isinstance(files, list) and files, 'wasm-cache.json lists the files', f'{list_s}, {len(files) if isinstance(files, list) else 0} entries', (list_s, list_h, (200,)))
    if not isinstance(files, list):
        files = []
    wasm = next((f for f in files if f.get('url', '').endswith('.wasm')), None)
    # The container the Range probes read: the first listed one that holds a whole merged read (a Shipping stage lists a
    # 16-byte global.ucas first, too small to show a partial answer or a size-dependent one), else the largest. Only
    # entries with a size the probes can check count, and not those listed with parts (a file over a host's per-file limit,
    # which the host serves only as its parts): .ucas files, else the Content/Paks files
    def usable(entries):
        return [f for f in entries if isinstance(f.get('size'), int) and not isinstance(f.get('size'), bool) and f['size'] > 0
                and not f.get('parts')]
    ucas = [f for f in files if f.get('url', '').endswith('.ucas')]
    paks = [f for f in files if '/Content/Paks/' in f.get('url', '')]
    probes = usable(ucas) or usable(paks)
    container = next((f for f in probes if f['size'] >= MERGED_BYTES), None) or max(probes, key=lambda f: f['size'], default=None)
    def count(value):
        """value as a byte count (an int), or None: a whole number of 0 or more, a JSON float with no fractional part (10244.0)
        included, as sw.js compares a size; a bool, a fraction or anything else is no size."""
        if isinstance(value, bool) or not isinstance(value, (int, float)):
            return None
        if isinstance(value, float) and not value.is_integer():
            return None
        return int(value) if value >= 0 else None
    parts = wasm.get('parts') if wasm else None
    if isinstance(parts, list) and parts:
        # A .wasm over a host's per-file limit is listed with its parts and hosted only as them: the page's data cache
        # fetches each part at new URL(part.url, scope) + '?v=' + part.sha1 (part_url()), in order, and joins their bodies (sw.js
        # fetchWhole()); the .wasm's own URL is asked for only by the data cache's network fallback, which such a host
        # cannot answer, so it is not checked. sw.js reads a part's url and sha1 only: a part's own size is compared when
        # the listing gives one, and the joined length is judged against the .wasm's listed size, as sw.js fill() does.
        # Each part is read to the bytes the .wasm can still take and one byte
        page_origin = origin(page_url)
        listed = count(wasm.get('size'))
        problems, foreign, total, failed = [], [], 0, None
        for i, part in enumerate(parts):
            part = part if isinstance(part, dict) else {}
            purl, why = part_url(base, part)
            if purl is None:   # webdoctor checks only part urls it can build exactly as the page does
                problems.append(f'part {i}: {part.get("url")!r}: {why}; webdoctor checks only part urls of plain segments with a 40-hex sha1')
                if failed is None:
                    failed = (0, {ERROR: f'part {i}: {part.get("url")!r} is not a part webdoctor can check'}, (200,))
                continue
            psize = count(part.get('size'))
            cap = (listed - total + 1) if listed is not None else (psize + 1 if psize is not None else True)
            s, h, body, final = request(purl, page=page_url, headers={'Origin': page_origin}, read=max(cap, 1) if cap is not True else True,
                                        final_url=True)
            if failed is None and (ERROR in h or s != 200):
                failed = (s, h, (200,))
            total += len(body)
            if ERROR in h or s != 200 or (psize is not None and len(body) != psize) or h.get('content-encoding'):
                problems.append(f'part {i} {part.get("url")}: {s} {len(body)} bytes' + (f', listed {psize}' if psize is not None else '') +
                                (f' Content-Encoding={h["content-encoding"]}' if h.get('content-encoding') else '') +
                                (f' ({h[ERROR]})' if ERROR in h else ''))
            acao = h.get('access-control-allow-origin', '').strip()
            if origin(final) != page_origin and acao not in ('*', page_origin):
                foreign.append(f'part {i}: {final}: ' + ('an invalid port, so no origin' if origin(final).startswith('(no origin') else
                                                          f'Access-Control-Allow-Origin={h.get("access-control-allow-origin")}'))
        # a part that failed or answered another status fails every check made from the parts, with the reason
        add(not problems, 'the .wasm\'s parts answer 200 (the data cache joins them)',
            '; '.join(problems) or f'{len(parts)} parts, {total} bytes', failed)
        add(not foreign, 'the .wasm\'s parts are on the page\'s origin, or allow the page (CORS)', '; '.join(foreign) or 'same origin', failed)
        add(listed is None or total == listed, 'the .wasm\'s parts add up to its listed size',
            f'{total} bytes, listed {listed}' if listed is not None else f'{total} bytes, no size listed', failed)
    elif wasm:
        page_origin = origin(page_url)
        s, h, body, wasm_url = request(base + wasm['url'], page=page_url, headers={'Accept-Encoding': 'br', 'Origin': page_origin}, read=True, final_url=True)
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
        expect = wasm.get('br') if enc == 'br' else wasm.get('size')
        add(not expect or len(body) == expect, f'the whole-file .wasm GET is complete ({enc or "identity"})', f'{len(body)} bytes, expected {expect}', r)
    if (ucas or paks) and not container:
        add(False, 'a listed container can be read in ranges', 'no listed .ucas or Content/Paks file has a usable size (an integer above 0, and not listed with parts), so the Range checks cannot run', None)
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
        s, h, _ = request(url, page=page_url, method='HEAD', read=False)
        add(h.get('content-length') == str(size), 'HEAD reports the listed size', f'{s} {h.get("content-length")} vs {size}', (s, h, (200,)))
        parts = urllib.parse.urlsplit(url)
        d, name = parts.path.rsplit('/', 1)
        double = urllib.parse.urlunsplit((parts.scheme, parts.netloc, d + '//' + name, '', ''))
        s, h, _ = request(double, page=page_url, headers={'Range': 'bytes=0-15', **RANGE_HEADERS}, read=False)
        add(s in (200, 206), 'a <dir>//<name> URL answers (the engine\'s fetch backend asks for it)', f'{s}', (s, h, (200, 206)))
    # 5) the fetch backend's first read of a file it serves (FirstFetch): two chunks from byte 0. On a file shorter than
    # that the range runs past its end, which a server answers with the file's bytes up to its end (RFC 9110, 14.1.2);
    # FirstFetch also takes a 200 of the whole file, and reads a 416 as an empty file. The body is read to the range and
    # one byte, whatever the status: a 200 of a longer file is judged on its length and those bytes
    fetched = [f for f in usable(paks) if not f.get('url', '').endswith('.ucas')]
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
    return {'base': base, 'checks': out, 'pass': all(c['pass'] for c in out)}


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
        # a host that answers index.html with 404 (and its usual headers)
        class M(make_handler(root, True)):
            def do_GET(self):
                if self.path.endswith('index.html'):
                    self.send_error(404)
                    return
                return super().do_GET()
        return M
    K4, K206, KCR, KENC = '4 MiB Range read', 'Range read answers 206', 'Content-Range and length', 'the range is not compressed'
    KSZ, KHEAD, KDBL, KNONE = 'the size read', 'HEAD reports', '<dir>//<name>', 'a listed container can be read'
    KHTML, KISO, KIMM = 'index.html is served', 'cross-origin isolated', 'not cached as immutable'
    KUN, KFF = 'an unaligned Range read', 'the fetch backend\'s first read'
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
             (shipping, page_missing, {KHTML: 'answered 404', KISO: 'answered 404', KIMM: 'answered 404'}, 'pakchunk0.ucas',
              'a 404 for index.html fails its header checks too (its COOP/COEP do not count)'),
             (wrong_total, correct, {K4: f'/{big} ', KCR: f'/{big} ', KSZ: f'/{big} ', KUN: f'/{big} ', KHEAD: f'{big} vs {big + 1}'}, '',
              'a size after the slash that is not the listed size fails every probe and HEAD'),
             (small, correct, {}, 'global.ucas: bytes 0-15/16 16 bytes', 'a stage with only a 16-byte container passes on bytes 0-15/16'),
             (largest, correct, {}, 'b.ucas: bytes 0-204799/204800', 'without a 4 MiB container the largest one is probed'),
             (first_big, correct, {}, 'c.ucas', 'the first container of 4 MiB or more is probed, not the largest'),
             (ucas_first, correct, {}, 's.ucas: bytes 0-262143/307200', 'a .ucas is probed before a larger Content/Paks .pak'),
             (parted, correct, {}, 'pakchunk0.ucas', 'a container listed with parts (not served at its own URL) is never probed'),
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
            with open(os.path.join(d, 'index.html'), 'w') as f:
                f.write('<html></html>')
            with open(os.path.join(d, 'sw.js'), 'w') as f:
                f.write('//')
            listing = []
            for url, size, listed in files:
                if listed == 'parts':   # listed by its parts only; its own URL is not served
                    listing.append({'url': url, 'size': big, 'parts': [{'url': url + '.part0', 'size': big, 'sha1': '0' * 40}]})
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
            with open(os.path.join(d, 'wasm-cache.json'), 'w') as f:
                json.dump(listing, f)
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
    iso = 'index.html is cross-origin isolated'
    redirect_check = 'index.html answers at <folder>/'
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
    moved_308 = redirecting(lambda path: path == '/index.html', lambda path: '/v2' + path, 308)   # as moved, with a 308
    parser_raises = bool(page_metas(b'<html><![foo bar]></html>')[1])   # html.parser raises here in some versions (3.11)
    asked = []   # the paths the recording host was asked for

    def recording(root):
        class Q(bare_host(root)):
            def do_GET(self):
                asked.append(self.path)
                return super().do_GET()
        return Q
    def bad_first(root):
        # a host without headers whose index.html has markup the parser may not read before its ue-sw-isolation 1 meta
        class F(bare_host(root)):
            def do_GET(self):
                if self.path != '/index.html':
                    return super().do_GET()
                body = b'<html><![foo bar]><meta name="ue-sw-isolation" content="1"></html>'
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
    moved = redirecting(lambda path: path == '/index.html', lambda path: '/v2' + path)   # nothing else outside /v2/

    def write_stage(root, meta, listing):
        os.makedirs(os.path.join(root, 'G', 'Binaries', 'Wasm'), exist_ok=True)
        os.makedirs(os.path.join(root, 'G', 'Content', 'Paks'), exist_ok=True)
        for page in ('index.html', 'game.html'):
            with open(os.path.join(root, page), 'w') as f:
                f.write(f'<html><head><meta name="ue-sw-isolation" content="{meta}"></head></html>')
        with open(os.path.join(root, 'sw.js'), 'w') as f:
            f.write('//')
        with open(os.path.join(root, 'G', 'Binaries', 'Wasm', 'G.wasm'), 'wb') as f:
            f.write(b'\0asm' + b'\1' * 5000)
        with open(os.path.join(root, 'G', 'Content', 'Paks', 'p.ucas'), 'wb') as f:
            f.write(bytes(range(256)) * 20)
        with open(os.path.join(root, 'wasm-cache.json'), 'wb') as f:   # bytes: as written (a BOM case), else as JSON
            f.write(listing if isinstance(listing, bytes) else json.dumps(listing).encode())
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
                     (plain_js, '1', listing, {iso: 'not served as JavaScript', 'sw.js is served as JavaScript': 'sw.js?isolate=1'},
                      'not served as JavaScript', False, 'ue-sw-isolation 1 fails when sw.js?isolate=1 is not JavaScript'),
                     (bare_host, '1', {'sw': 'off'}, {iso: '"sw": "off"', 'wasm-cache.json lists the files': '0 entries'},
                      '"sw": "off"', False, 'ue-sw-isolation 1 fails when wasm-cache.json turns the service worker off'),
                     (sw_redirect, '1', listing, {iso: 'redirects', 'sw.js is served as JavaScript': 'redirects'}, 'redirects', False,
                      'ue-sw-isolation 1 fails when sw.js?isolate=1 redirects (a worker script cannot), and so does the sw.js check'),
                     (plain_sw_redirect, '0', listing, {'sw.js is served as JavaScript': 'redirects'}, 'COOP=same-origin', False,
                      'a sw.js that redirects fails the sw.js check without the meta too (redirect mode "error")'),
                     (recording, '1', listing, {}, 'the service worker adds them', ('', '/?audiothread=0'),
                      'a stage URL with a query: the query drops out of every URL webdoctor derives'),
                     (clean_urls, '0', listing, {redirect_check: 'cannot judge a page served under another name'}, '', ('v2', '/v2/'),
                      'an index.html redirected to its folder without the slash: one failing check, the same-folder hint, the report ends'),
                     (to_folder, '0', listing, {}, 'COOP=same-origin', ('v2', '/v2/'),
                      'an index.html redirected to its folder (/v2/index.html to /v2/) is judged'),
                     (to_name, '0', listing, {redirect_check: 'cannot judge a page served under another name'}, '', ('v2', '/v2/'),
                      'an index.html redirected to another name in its folder (/v2/index): one failing check, the same-folder hint'),
                     (to_v3, '0', listing, {redirect_check: '/v3/'}, '', ('v2', '/v2/'),
                      'an index.html redirected to another folder (/v3/): one failing check naming that folder, the report ends'),
                     (to_other_origin, '0', listing, {redirect_check: 'run webdoctor on http://127.0.0.1:'}, '', False,
                      'an index.html redirected to another origin (as http to https): one failing check naming its folder'),
                     (strip_index, '1', listing, {}, 'the service worker adds them', False,
                      'an index.html redirected to its own folder (a host that strips index.html) passes'),
                     (moved_308, '1', listing, {redirect_check: 'run webdoctor on http://127.0.0.1:'}, '', ('both', '/'),
                      'an index.html that redirects into /v2/ with a 308 is followed, as browsers do'),
                     (bare_host, unreadable_meta, listing, {}, 'the service worker adds them', False,
                      'an index.html the parser cannot read past its ue-sw-isolation 1 meta passes: the meta was read'),
                     (bad_first, '1', listing, {iso: 'cannot be read'} if parser_raises else {},
                      'cannot be read' if parser_raises else 'the service worker adds them', False,
                      'an index.html the parser cannot read before its meta fails isolation with the reason instead of raising'),
                     (bare_host, '1', b'\xef\xbb\xbf{"sw": "off"}', {iso: '"sw": "off"', 'wasm-cache.json lists the files': '0 entries'},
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
                     (moved, '1', listing, {redirect_check: 'run webdoctor on http://127.0.0.1:'}, '', ('both', '/'),
                      'an index.html that redirects into /v2/ is one failing check naming the target; the rest is judged in the given folder'))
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
                    and note in detail and (any(c['check'].startswith(wasm_check) for c in r['checks']) or not isinstance(files, list) or
                                            (len(r['checks']) == 1 and r['checks'][0]['check'].startswith(redirect_check)))
                ok &= hit
                print(('pass ' if hit else 'FAIL ') + what + ('' if hit else f' ({[(c["check"], c["detail"]) for c in failed]}; {detail})'))
        finally:
            for s in cdns:
                s.stop()
        hit = bool(asked) and asked[0] == '/index.html' and not any('audiothread' in a for a in asked)
        ok &= hit
        print(('pass ' if hit else 'FAIL ') + 'no request carries the query of the stage URL' + ('' if hit else f' ({asked})'))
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
             ((cut, len(body) - cut), len(body), None, True, [korigin], 'a part redirected to another origin without CORS fails'))
    for sizes, listed, drop, foreign, want, what in cases:
        asked.clear()
        with tempfile.TemporaryDirectory() as d:
            os.makedirs(os.path.join(d, 'G', 'Binaries', 'Wasm'))
            os.makedirs(os.path.join(d, 'G', 'Content', 'Paks'))
            with open(os.path.join(d, 'index.html'), 'w') as f:
                f.write('<html></html>')
            with open(os.path.join(d, 'sw.js'), 'w') as f:
                f.write('//')
            for i, (a, z) in enumerate(((0, cut), (cut, len(body)))):
                with open(os.path.join(d, 'G', 'Binaries', 'Wasm', f'G.wasm.{i}'), 'wb') as f:
                    f.write(body[a:z])
            with open(os.path.join(d, 'G', 'Content', 'Paks', 'p.ucas'), 'wb') as f:
                f.write(bytes(range(256)) * 20)
            listing = [{'url': 'G/Binaries/Wasm/G.wasm', 'size': listed, 'sha1': '1' * 40,
                        'parts': [dict({'url': f'G/Binaries/Wasm/G.wasm.{i}', 'sha1': f'{i}' * 40}, **({} if n is None else {'size': n}))
                                  for i, n in enumerate(sizes)]},
                       {'url': 'G/Content/Paks/p.ucas', 'size': 5120}]
            with open(os.path.join(d, 'wasm-cache.json'), 'w') as f:
                json.dump(listing, f)
            srv = other = None
            try:
                other = serve(make_handler(d, False)) if foreign else None
                srv = serve(host(d, drop, other))
                r = doctor(f'http://127.0.0.1:{srv.server_address[1]}/')
            except Exception as e:
                r = {'checks': [{'pass': False, 'check': 'the case raised', 'detail': repr(e)}]}
            finally:
                for x in (srv, other):
                    if x:
                        x.stop()
        failed = [c['check'] for c in r['checks'] if not c['pass']]
        hit = len(failed) == len(want) and all(any(w in f for f in failed) for w in want) and \
            not any(a.split('?')[0].endswith('/G.wasm') for a in asked) and \
            any(a == f'/G/Binaries/Wasm/G.wasm.0?v={"0" * 40}' for a in asked)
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
            with open(os.path.join(d, 'index.html'), 'w') as f:
                f.write('<html></html>')
            with open(os.path.join(d, 'sw.js'), 'w') as f:
                f.write('//')
            for name, data in (('G.wasm', body), ('G.wasm.0', body[:cut]), ('G.wasm.1', body[cut:])):
                with open(os.path.join(w, name), 'wb') as f:
                    f.write(data)
            with open(os.path.join(d, 'G', 'Content', 'Paks', 'p.ucas'), 'wb') as f:
                f.write(bytes(range(256)) * 20)
            entry = {'url': 'G/Binaries/Wasm/G.wasm', 'size': len(body), 'sha1': '9' * 40}
            if parted:
                entry['parts'] = [{'url': 'G/Binaries/Wasm/G.wasm.0', 'sha1': '0' * 40}, {'url': url1, 'sha1': sha1_1}]
            with open(os.path.join(d, 'wasm-cache.json'), 'w') as f:
                json.dump([entry, {'url': 'G/Content/Paks/p.ucas', 'size': 5120}], f)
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


def self_test():
    ok = range_probe_test()
    ok &= wasm_parts_test()
    ok &= browser_rules_test()
    ok &= isolation_test()
    with tempfile.TemporaryDirectory() as d:
        os.makedirs(os.path.join(d, 'G', 'Binaries', 'Wasm'))
        os.makedirs(os.path.join(d, 'G', 'Content', 'Paks'))
        open(os.path.join(d, 'index.html'), 'w').write('<html></html>')
        open(os.path.join(d, 'sw.js'), 'w').write('//')
        open(os.path.join(d, 'G', 'Binaries', 'Wasm', 'G.wasm'), 'wb').write(b'\0asm' + b'\1' * 5000)
        open(os.path.join(d, 'G', 'Content', 'Paks', 'p.ucas'), 'wb').write(bytes(range(256)) * 20)
        json.dump([{'url': 'G/Binaries/Wasm/G.wasm', 'size': 5004}, {'url': 'G/Content/Paks/p.ucas', 'size': 5120}],
                  open(os.path.join(d, 'wasm-cache.json'), 'w'))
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
    ap.add_argument('base', nargs='?')
    ap.add_argument('--json')
    ap.add_argument('--self-test', action='store_true')
    a = ap.parse_args()
    if hasattr(sys.stdout, 'reconfigure'):   # a URL in a detail may not be encodable on the console
        sys.stdout.reconfigure(errors='backslashreplace')
    if a.self_test:
        return self_test()
    if not a.base:
        ap.print_usage()
        return 2
    r = doctor(a.base)
    for c in r['checks']:
        print(('pass ' if c['pass'] else 'FAIL ') + c['check'] + (f'  [{c["detail"]}]' if c['detail'] else ''))
    if a.json:
        with open(a.json, 'w', encoding='utf-8', newline='\n') as f:
            json.dump(r, f, indent=1)
    print('all passed' if r['pass'] else 'FAILED')
    return 0 if r['pass'] else 1


if __name__ == '__main__':
    sys.exit(main())
