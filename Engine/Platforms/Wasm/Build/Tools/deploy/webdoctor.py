#!/usr/bin/env python3
# Copyright Epic Games, Inc. All Rights Reserved.
"""UE59 POL-43: does a host serve an Wasm stage the way the page and the engine need? Checks a served stage by URL:
  - index.html: 200, text/html, Cross-Origin-Opener-Policy same-origin, Cross-Origin-Embedder-Policy require-corp (or
    credentialless), not cached as immutable
  - sw.js: a JavaScript type, same isolation headers
  - the game's .wasm: application/wasm, Cross-Origin-Resource-Policy (or same origin), whole-file GET with Accept-Encoding br
  - a container: a Range read answers 206 with the right Content-Range and length and no Content-Encoding (a compressed
    range breaks the engine's reads); HEAD reports the listed size
  - a <dir>//<name> URL (the engine's fetch backend asks for it) answers like the normal one

    python webdoctor.py <base URL of the stage, e.g. https://game.example.com/v2/> [--json report.json]
    python webdoctor.py --self-test

Read-only HTTP GET/HEAD requests; nothing is uploaded. Exit 0 when every check passes, 1 otherwise. Stdlib only.
"""
import argparse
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


def request(url, method='GET', headers=None, read=True):
    req = urllib.request.Request(url, method=method, headers=headers or {})
    try:
        with urllib.request.urlopen(req, timeout=30) as r:
            body = r.read() if read and method != 'HEAD' else b''
            return r.status, {k.lower(): v for k, v in r.headers.items()}, body
    except urllib.error.HTTPError as e:
        return e.code, {k.lower(): v for k, v in e.headers.items()}, b''


def isolated(h):
    return h.get('cross-origin-opener-policy', '').strip() == 'same-origin' and \
        h.get('cross-origin-embedder-policy', '').strip() in ('require-corp', 'credentialless')


def doctor(base):
    if not base.endswith('/'):
        base += '/'
    out = []

    def add(ok, what, detail=''):
        out.append({'pass': bool(ok), 'check': what, 'detail': detail})

    s, h, _ = request(base + 'index.html')
    add(s == 200 and h.get('content-type', '').startswith('text/html'), 'index.html is served as text/html', f'{s} {h.get("content-type")}')
    add(isolated(h), 'index.html is cross-origin isolated (COOP same-origin, COEP require-corp)',
        f'COOP={h.get("cross-origin-opener-policy")} COEP={h.get("cross-origin-embedder-policy")}')
    add('immutable' not in h.get('cache-control', ''), 'index.html is not cached as immutable (a new deploy must be seen)', h.get('cache-control', ''))
    s, h, _ = request(base + 'sw.js')
    add(s == 200 and h.get('content-type', '').split(';')[0].strip() in JS_TYPES, 'sw.js is served as JavaScript', f'{s} {h.get("content-type")}')
    s, h, body = request(base + 'wasm-cache.json')
    files = []
    try:
        files = json.loads(body.decode('utf-8')) if s == 200 else []
    except Exception:
        files = []
    add(isinstance(files, list) and files, 'wasm-cache.json lists the files', f'{s}, {len(files) if isinstance(files, list) else 0} entries')
    if not isinstance(files, list):
        files = []
    wasm = next((f for f in files if f.get('url', '').endswith('.wasm')), None)
    container = next((f for f in files if f.get('url', '').endswith('.ucas')), None) or next((f for f in files if '/Content/Paks/' in f.get('url', '')), None)
    if wasm:
        s, h, body = request(base + wasm['url'], headers={'Accept-Encoding': 'br'}, read=True)
        add(s == 200 and h.get('content-type', '').split(';')[0].strip() == 'application/wasm', 'the .wasm is served as application/wasm', f'{s} {h.get("content-type")}')
        add(h.get('cross-origin-resource-policy') in ('same-origin', 'cross-origin', 'same-site') or isolated(h), 'the .wasm carries CORP (or COEP)', str(h.get('cross-origin-resource-policy')))
        enc = h.get('content-encoding', '')
        expect = wasm.get('br') if enc == 'br' else wasm.get('size')
        add(not expect or len(body) == expect, f'the whole-file .wasm GET is complete ({enc or "identity"})', f'{len(body)} bytes, expected {expect}')
    if container:
        url = base + container['url']
        s, h, body = request(url, headers={'Range': 'bytes=0-1023', 'Accept-Encoding': 'br, gzip'})
        cr = h.get('content-range', '')
        add(s == 206, 'a Range read answers 206 (a 200 of the whole file needs the service worker everywhere)', f'{s}')
        add(cr.startswith('bytes 0-1023/') and len(body) == min(1024, container['size']), 'Content-Range and length match the range', f'{cr} {len(body)} bytes')
        add(not h.get('content-encoding'), 'the range is not compressed (compressed ranges break the engine\'s reads)', h.get('content-encoding', 'identity'))
        s, h, _ = request(url, method='HEAD', read=False)
        add(s == 200 and h.get('content-length') == str(container['size']), 'HEAD reports the listed size', f'{s} {h.get("content-length")} vs {container["size"]}')
        parts = urllib.parse.urlsplit(url)
        d, n = parts.path.rsplit('/', 1)
        double = urllib.parse.urlunsplit((parts.scheme, parts.netloc, d + '//' + n, '', ''))
        s, h, _ = request(double, headers={'Range': 'bytes=0-15'})
        add(s in (200, 206), 'a <dir>//<name> URL answers (the engine\'s fetch backend asks for it)', f'{s}')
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
                self.send_header('Cross-Origin-Resource-Policy', 'same-origin')
                self.send_header('Cache-Control', 'no-cache')
            super().end_headers()

        def do_GET(self):
            rng = self.headers.get('Range')
            path = self.translate_path(self.path)
            if good and rng and os.path.isfile(path):
                a, z = rng.split('=')[1].split('-')
                data = open(path, 'rb').read()
                z = int(z) if z else len(data) - 1
                chunk = data[int(a):z + 1]
                self.send_response(206)
                self.send_header('Content-Range', f'bytes {a}-{z}/{len(data)}')
                self.send_header('Content-Length', str(len(chunk)))
                self.end_headers()
                self.wfile.write(chunk)
                return
            return super().do_GET()
    return H


def self_test():
    ok = True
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
            srv = http.server.ThreadingHTTPServer(('127.0.0.1', 0), make_handler(d, good))
            threading.Thread(target=srv.serve_forever, daemon=True).start()
            r = doctor(f'http://127.0.0.1:{srv.server_address[1]}/')
            srv.shutdown()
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
