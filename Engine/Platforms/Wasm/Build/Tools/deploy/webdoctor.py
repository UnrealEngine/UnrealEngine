#!/usr/bin/env python3
# Copyright Epic Games, Inc. All Rights Reserved.
"""Does a host serve a Wasm stage the way the page and the engine need? Checks a served stage by URL:
  - index.html: 200, text/html, Cross-Origin-Opener-Policy same-origin, Cross-Origin-Embedder-Policy require-corp (or
    credentialless), not cached as immutable
  - sw.js: a JavaScript type, same isolation headers
  - the game's .wasm: application/wasm, Cross-Origin-Resource-Policy (or same origin), whole-file GET with Accept-Encoding br
  - a container (the first listed one of at least 4 MiB, else the largest), read as the engine reads it, with
    Accept-Encoding identity as browsers send with a Range: a 4 MiB range (its body read only on a 206), a 256 KiB range
    and a 1-byte range at offset 0 each answer 206 with the right Content-Range (its size after the slash included), the
    right number of bytes and no Content-Encoding (a compressed range breaks the engine's reads); HEAD reports the listed
    size
  - a request that fails, is cut short or answers another status than the one asked for fails every check made from it,
    with the reason
  - a <dir>//<name> URL (the engine's fetch backend asks for it) answers like the normal one

    python webdoctor.py <base URL of the stage, e.g. https://game.example.com/v2/> [--json report.json]
    python webdoctor.py --self-test      (also runs the engine's ../web/serve.py as one of its correct hosts)

Read-only HTTP GET/HEAD requests; nothing is uploaded. Exit 0 when every check passes, 1 otherwise. Stdlib only.
"""
import argparse
import http.client
import http.server
import json
import os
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
RANGE_HEADERS = {'Accept-Encoding': 'identity'}
ERROR = '(error)'   # the key request() reports a failed connection under (no header name can hold parentheses)


def request(url, method='GET', headers=None, read=True):
    """(status, lower-cased headers, body). read: True for the whole body, False for none, a byte count to read at most
    (so a host that answers a range with the whole file costs no more than that), or a function of the status that
    returns one of those, called once the status has arrived. A request that fails sets headers[ERROR] to the reason: with
    status 0 when no response arrived, with the response's status and headers when its body was cut short (the
    connection dropped before Content-Length)."""
    try:
        req = urllib.request.Request(url, method=method, headers=headers or {})
        with urllib.request.urlopen(req, timeout=30) as r:
            h = {k.lower(): v for k, v in r.headers.items()}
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
            return r.status, h, body
    except urllib.error.HTTPError as e:
        return e.code, {k.lower(): v for k, v in e.headers.items()}, b''
    except (urllib.error.URLError, http.client.HTTPException, OSError, ValueError) as e:
        return 0, {ERROR: f'{type(e).__name__}: {getattr(e, "reason", e)}'}, b''


def isolated(h):
    return h.get('cross-origin-opener-policy', '').strip() == 'same-origin' and \
        h.get('cross-origin-embedder-policy', '').strip() in ('require-corp', 'credentialless')


def doctor(base):
    if not base.endswith('/'):
        base += '/'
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

    s, h, _ = request(base + 'index.html')
    r = (s, h, (200,))
    add(h.get('content-type', '').startswith('text/html'), 'index.html is served as text/html', f'{s} {h.get("content-type")}', r)
    add(isolated(h), 'index.html is cross-origin isolated (COOP same-origin, COEP require-corp)',
        f'COOP={h.get("cross-origin-opener-policy")} COEP={h.get("cross-origin-embedder-policy")}', r)
    add('immutable' not in h.get('cache-control', ''), 'index.html is not cached as immutable (a new deploy must be seen)', h.get('cache-control', ''), r)
    s, h, _ = request(base + 'sw.js')
    add(h.get('content-type', '').split(';')[0].strip() in JS_TYPES, 'sw.js is served as JavaScript', f'{s} {h.get("content-type")}', (s, h, (200,)))
    s, h, body = request(base + 'wasm-cache.json')
    files = []
    try:
        files = json.loads(body.decode('utf-8')) if s == 200 else []
    except Exception:
        files = []
    add(isinstance(files, list) and files, 'wasm-cache.json lists the files', f'{s}, {len(files) if isinstance(files, list) else 0} entries', (s, h, (200,)))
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
    if wasm:
        s, h, body = request(base + wasm['url'], headers={'Accept-Encoding': 'br'}, read=True)
        r = (s, h, (200,))
        add(h.get('content-type', '').split(';')[0].strip() == 'application/wasm', 'the .wasm is served as application/wasm', f'{s} {h.get("content-type")}', r)
        add(h.get('cross-origin-resource-policy') in ('same-origin', 'cross-origin', 'same-site') or isolated(h), 'the .wasm carries CORP (or COEP)', str(h.get('cross-origin-resource-policy')), r)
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
        s, h, body = request(url, headers={'Range': f'bytes=0-{MERGED_BYTES - 1}', **RANGE_HEADERS}, read=lambda status: n + 1 if status == 206 else False)
        cr, enc = h.get('content-range', ''), h.get('content-encoding')
        add(cr.strip() == f'bytes 0-{n - 1}/{size}' and len(body) == n and not enc,
            'a 4 MiB Range read (the engine\'s merged reads) answers 206 with its range, its bytes and no compression',
            f'{container["url"]}: {s} Content-Range={cr} {len(body)} bytes Content-Encoding={enc}', (s, h, (206,)))
        # 2) one 256 KiB block, read to one byte more than the range: enough to see a longer answer, and a whole-file 200
        # costs no more than that
        n = min(BLOCK_BYTES, size)
        s, h, body = request(url, headers={'Range': f'bytes=0-{BLOCK_BYTES - 1}', **RANGE_HEADERS}, read=n + 1)
        r = (s, h, (206,))
        cr = h.get('content-range', '')
        add(s == 206, 'a Range read answers 206 (a 200 of the whole file needs the service worker everywhere)',
            f'{s}' + ('; the host ignores Range (a whole-file 200)' if s == 200 else ''), r)
        add(cr.strip() == f'bytes 0-{n - 1}/{size}' and len(body) == n, 'Content-Range and length match the range',
            f'{container["url"]}: {cr} {len(body)} bytes', r)
        add(not h.get('content-encoding'), 'the range is not compressed (compressed ranges break the engine\'s reads)', h.get('content-encoding', 'identity'), r)
        # 3) FirstFetch's size read of a .ucas
        s, h, body = request(url, headers={'Range': 'bytes=0-0', **RANGE_HEADERS}, read=2)
        cr = h.get('content-range', '')
        enc = h.get('content-encoding')
        add(cr.strip() == f'bytes 0-0/{size}' and len(body) == 1 and not enc, 'the size read (bytes=0-0) answers bytes 0-0/<listed size>',
            f'{s} {cr} {len(body)} bytes Content-Encoding={enc}', (s, h, (206,)))
        s, h, _ = request(url, method='HEAD', read=False)
        add(h.get('content-length') == str(size), 'HEAD reports the listed size', f'{s} {h.get("content-length")} vs {size}', (s, h, (200,)))
        parts = urllib.parse.urlsplit(url)
        d, name = parts.path.rsplit('/', 1)
        double = urllib.parse.urlunsplit((parts.scheme, parts.netloc, d + '//' + name, '', ''))
        s, h, _ = request(double, headers={'Range': 'bytes=0-15', **RANGE_HEADERS}, read=False)
        add(s in (200, 206), 'a <dir>//<name> URL answers (the engine\'s fetch backend asks for it)', f'{s}', (s, h, (200, 206)))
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
        # a host whose range answers are answer(n, data): (bytes sent, Content-Length or None for chunked), the right
        # Content-Range for the n bytes asked (clamped to the file), and the connection closed after the answer
        def make(root):
            class R(make_handler(root, True)):
                protocol_version = 'HTTP/1.1'

                def do_GET(self):
                    if not self.headers.get('Range'):
                        self.close_connection = True
                        return super().do_GET()
                    with open(self.translate_path(self.path), 'rb') as f:
                        data = f.read()
                    z = min(int(self.headers['Range'].split('-')[1]), len(data) - 1)
                    sent, length = answer(z + 1, data)
                    self.send_response(206)
                    self.send_header('Content-Range', f'bytes 0-{z}/{len(data)}')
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
    ranges = (K4, K206, KCR, KENC, KSZ)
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
    # (the stage's files, the host, {every check that must fail: words its detail must hold}, the words the Content-Range
    #  check's detail must hold when it passes, what it shows)
    cases = ((shipping, correct, {}, f'pakchunk0.ucas: bytes 0-{BLOCK_BYTES - 1}/{big} {BLOCK_BYTES} bytes',
              'a correct host passes; the probes read the large container, not global.ucas'),
             (shipping, engine_server, {}, 'pakchunk0.ucas', 'the engine\'s serve.py passes'),
             (shipping, chunked, {}, 'pakchunk0.ucas', 'a correct chunked 206 (no Content-Length) passes'),
             (shipping, compressing(1, only_when_asked=True), {}, 'pakchunk0.ucas',
              'a host that compresses only when the request offers gzip passes (every range probe offers identity)'),
             (shipping, compressing(1), {K4: 'gzip', KENC: 'gzip', KSZ: 'Content-Encoding=gzip'}, '',
              'a host that compresses every range answer fails all three range probes'),
             (shipping, long, {K4: f'{MERGED_BYTES + 1} bytes', KCR: f'{BLOCK_BYTES + 1} bytes', KSZ: '2 bytes'}, '',
              'answers one byte longer than asked fail every range probe (each reads one byte past its range)'),
             (shipping, compressing(mib), {K4: 'Content-Encoding=gzip'}, '',
              'a host that compresses range answers of 1 MiB or more fails the 4 MiB read'),
             (shipping, compressing(64 * 1024), {K4: 'gzip', KENC: 'gzip'}, '',
              'a host that compresses range answers of 64 KiB or more fails the 4 MiB and 256 KiB reads'),
             (shipping, short, {K4: f'{mib} bytes'}, '', 'a host that declares and sends at most 1 MiB fails the 4 MiB read'),
             (shipping, cut, {K4: 'IncompleteRead'}, '', 'a host that drops the 4 MiB answer after 1 MiB fails it, with the reason'),
             (shipping, ignoring, {K4: 'answered 200', K206: 'the host ignores Range', KCR: 'answered 200', KENC: 'answered 200',
                                   KSZ: 'answered 200'}, '',
              'a host that ignores Range fails every range check, and the 256 KiB probe reads the range and one byte at most'),
             (shipping, ignoring_size_read, {KSZ: 'answered 200'}, '', 'a host that answers the 1-byte size read with the whole file fails'),
             (shipping, dropping, {K4: 'IncompleteRead', K206: 'IncompleteRead', KCR: 'IncompleteRead', KENC: 'IncompleteRead',
                                   KSZ: 'IncompleteRead'}, '', 'range answers whose connection drops halfway fail with the reason'),
             (shipping, closing, dict.fromkeys(ranges + (KDBL,), 'the request failed'), '',
              'a host that closes before answering a Range request fails those checks with the reason, not a traceback'),
             (shipping, block_short, {KCR: f'{BLOCK_BYTES - 1} bytes'}, '', 'a 256 KiB answer one byte short fails'),
             (shipping, size_read_long, {KSZ: '2 bytes'}, '', 'a size read that sends 2 bytes fails'),
             (shipping, status_for_ranges(416), dict.fromkeys(ranges + (KDBL,), 'answered 416'), '',
              'a host that answers ranges with 416 fails every range check, header checks included'),
             (shipping, page_missing, {KHTML: 'answered 404', KISO: 'answered 404', KIMM: 'answered 404'}, 'pakchunk0.ucas',
              'a 404 for index.html fails its header checks too (its COOP/COEP do not count)'),
             (wrong_total, correct, {K4: f'/{big} ', KCR: f'/{big} ', KSZ: f'/{big} ', KHEAD: f'{big} vs {big + 1}'}, '',
              'a size after the slash that is not the listed size fails every probe and HEAD'),
             (small, correct, {}, 'global.ucas: bytes 0-15/16 16 bytes', 'a stage with only a 16-byte container passes on bytes 0-15/16'),
             (largest, correct, {}, 'b.ucas: bytes 0-204799/204800', 'without a 4 MiB container the largest one is probed'),
             (first_big, correct, {}, 'c.ucas', 'the first container of 4 MiB or more is probed, not the largest'),
             (ucas_first, correct, {}, 's.ucas: bytes 0-262143/307200', 'a .ucas is probed before a larger Content/Paks .pak'),
             (parted, correct, {}, 'pakchunk0.ucas', 'a container listed with parts (not served at its own URL) is never probed'),
             (odd_sizes, correct, {}, 'g.pak: bytes 0-262143/307200',
              'sizes that are a string, a bool, missing or 0 are never probed; the Content/Paks .pak is'),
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
        if not want:
            hit = not failed and note in next((c['detail'] for c in r['checks'] if c['check'].startswith(KCR)), '')
        if host is ignoring:   # the read caps: no body for the 4 MiB probe, the range and one byte for the others
            for key, count in ((K4, 0), (KCR, BLOCK_BYTES + 1), (KSZ, 2)):
                hit &= any(key in c['check'] and f' {count} bytes' in c['detail'] for c in r['checks'])
        ok &= hit
        print(('pass ' if hit else 'FAIL ') + what + ('' if hit else f' ({[(c["check"], c["detail"]) for c in failed]})'))
    return ok


def self_test():
    ok = range_probe_test()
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
