#!/usr/bin/env python3
# Copyright Epic Games, Inc. All Rights Reserved.
"""Name the wasm frames of a Wasm stack trace. Emscripten's <game>.js.symbols (staged into
<archive>/Wasm-Debug by UAT) maps function indices to names ("123:FEngineLoop::Tick()"); a browser stack names frames as
wasm-function[123], $func123, or <url>.wasm:wasm-function[123]:0x1a2b. Works on a crash report (the page's error report JSON: its message
and lines) or any text.

    python symbolize.py --symbols <Game>.js.symbols <stack.txt | report.json | ->   (- reads stdin)
    python symbolize.py --self-test

Stdlib only; reads files, writes the named text to stdout.
"""
import argparse
import json
import re
import sys
import tempfile
import os

FRAME = re.compile(r'wasm-function\[(\d+)\]|\$func(\d+)\b')


def load_symbols(path):
    table = {}
    with open(path, encoding='utf-8', errors='replace') as f:
        for line in f:
            index, sep, name = line.rstrip('\n').partition(':')
            if sep and index.isdigit():
                table[int(index)] = name
    return table


def symbolize(text, table):
    def name(m):
        index = int(m.group(1) or m.group(2))
        found = table.get(index)
        return f'{m.group(0)} {found}' if found else m.group(0)
    return FRAME.sub(name, text)


def symbolize_input(data, table):
    try:
        report = json.loads(data)
    except ValueError:
        return symbolize(data, table)
    if isinstance(report, dict):
        for key in ('message',):
            if isinstance(report.get(key), str):
                report[key] = symbolize(report[key], table)
        if isinstance(report.get('lines'), list):
            report['lines'] = [symbolize(l, table) if isinstance(l, str) else l for l in report['lines']]
        return json.dumps(report, indent=1)
    return symbolize(data, table)


def self_test():
    ok = True
    with tempfile.TemporaryDirectory() as d:
        sym = os.path.join(d, 'Game.js.symbols')
        open(sym, 'w').write('0:main\n123:FEngineLoop::Tick()\n7:UE::Core::Private::Fatal(char const*)\n')
        table = load_symbols(sym)
        out = symbolize('at Game.wasm:wasm-function[123]:0x1a2b\n    at $func7 (x)\n    at wasm-function[999]', table)
        for want in ('wasm-function[123] FEngineLoop::Tick()', '$func7 UE::Core::Private::Fatal(char const*)', 'wasm-function[999]'):
            hit = want in out
            ok &= hit
            print(('pass' if hit else 'FAIL') + ' ' + want)
        rep = json.loads(symbolize_input(json.dumps({'kind': 'abort', 'message': 'RuntimeError at wasm-function[123]', 'lines': ['x $func7']}), table))
        hit = 'FEngineLoop::Tick()' in rep['message'] and 'Fatal' in rep['lines'][0]
        ok &= hit
        print(('pass' if hit else 'FAIL') + ' an error report JSON is named in its message and lines')
    print('all passed' if ok else 'FAILED')
    return 0 if ok else 1


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('input', nargs='?')
    ap.add_argument('--symbols')
    ap.add_argument('--self-test', action='store_true')
    a = ap.parse_args()
    if a.self_test:
        return self_test()
    if not a.symbols or not a.input:
        ap.print_usage()
        return 2
    data = sys.stdin.read() if a.input == '-' else open(a.input, encoding='utf-8', errors='replace').read()
    print(symbolize_input(data, load_symbols(a.symbols)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
