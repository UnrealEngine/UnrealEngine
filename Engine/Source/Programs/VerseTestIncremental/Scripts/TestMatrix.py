# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

"""Runs the .versetest files through VerseTestIncremental and writes the test matrix page for Leela.

The page is made of images, all the same width. The summary has a bar per phase for all the files together. Each directory of
tests then has its own matrix, with a row per .versetest file and a column per phase. A bar is green on the
left and red on the right in proportion to the asserts that pass, with the percentage on it. Grey means there
are asserts for that phase but the queries cannot run them yet. No bar means the file has none.

    python Engine/Source/Programs/VerseTestIncremental/Scripts/TestMatrix.py

With LEELA_API_TOKEN set to a token for the wiki, the images are uploaded and the page posted to the Verse
Incremental Compile wiki, replacing the previous one. Without it, the page body and the images are written
to --out, and --blob-ids gives the ids of the images if they are uploaded some other way.
"""

import argparse
import ctypes
import datetime
import hashlib
import json
import os
import re
import struct
import subprocess
import sys
import tempfile
import urllib.request
import uuid
import zlib

LEELA_URL = 'https://leela.on.epicgames.com/mcp'
WIKI = 'e353c535-caa9-4594-b2c0-75502f64c905'  # Verse Incremental Compile
DOMAIN = 'verse-incremental-compile'
PAGE_ID = 'test-matrix'
PAGE_CREATED = '2026-12-03T00:00:00Z'

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), *['..'] * 5))
TESTS = 'Engine/Source/Programs/VerseTestScriptCmd/Tests'
HOST = 'Engine/Binaries/Win64/VerseTestIncremental.exe'
PROJECT = 'VerseTestScript'

# (title, column heading, the asserts that end at this phase, whether the queries run it)
PHASES = [
    ('Parse', 'Parse', ['assert_valid_syntax', 'assert_syntax_error', 'assert_roundtrip'], True),
    ('Semantic analysis', 'Sema', ['assert_semantic_error'], True),
    ('IR generation', 'IR', ['assert_valid', 'assert_auto_qualification', 'assert_ir_error'], False),
    ('Codegen and link', 'Codegen', ['assert_bytecode', 'assert_link_error', 'assert_link_valid'], False),
    ('Execute', 'Execute', ['assert', 'assert_runtime_error', 'assert_success_or_runtime_error'], False),
]

# --- Images

PALETTE = [(255, 255, 255), (240, 242, 245), (36, 41, 47), (46, 160, 67), (207, 56, 56), (165, 165, 165), (70, 78, 88)]
PAPER, STRIPE, INK, GREEN, RED, GREY, HEADING = range(len(PALETTE))


class Canvas:
    def __init__(self, width, height):
        self.width = width
        self.rows = [bytearray(width) for _ in range(height)]

    def fill(self, x, y, width, height, color):
        for row in self.rows[y:y + height]:
            row[x:x + width] = bytes([color]) * width

    def png(self):
        def chunk(tag, data):
            return struct.pack('>I', len(data)) + tag + data + struct.pack('>I', zlib.crc32(tag + data))
        header = struct.pack('>IIBBBBB', self.width, len(self.rows), 8, 3, 0, 0, 0)
        palette = bytes(value for color in PALETTE for value in color)
        rows = b''.join(b'\x00' + bytes(row) for row in self.rows)
        return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', header) + chunk(b'PLTE', palette)
                + chunk(b'IDAT', zlib.compress(rows, 9)) + chunk(b'IEND', b''))


class Font:
    """Text drawn by Windows GDI, not antialiased, so a pixel is either the text's color or untouched."""

    MAX_WIDTH = 2048

    def __init__(self, face, size):
        gdi = ctypes.windll.gdi32
        handle, integer, unsigned = ctypes.c_void_p, ctypes.c_int, ctypes.c_uint
        for name, result, arguments in [
            ('CreateCompatibleDC', handle, [handle]),
            ('CreateDIBSection', handle, [handle, ctypes.c_char_p, unsigned, ctypes.POINTER(handle), handle, unsigned]),
            ('SelectObject', handle, [handle, handle]),
            ('CreateFontW', handle, [integer] * 5 + [unsigned] * 8 + [ctypes.c_wchar_p]),
            ('SetTextColor', unsigned, [handle, unsigned]),
            ('SetBkColor', unsigned, [handle, unsigned]),
            ('TextOutW', integer, [handle, integer, integer, ctypes.c_wchar_p, integer]),
            ('GetTextExtentPoint32W', integer, [handle, ctypes.c_wchar_p, integer, ctypes.POINTER(ctypes.c_long * 2)]),
            ('PatBlt', integer, [handle] + [integer] * 4 + [unsigned]),
        ]:
            function = getattr(gdi, name)
            function.restype, function.argtypes = result, arguments
        self.gdi = gdi
        self.dc = gdi.CreateCompatibleDC(None)
        # The ninth argument is DEFAULT_CHARSET and the twelfth NONANTIALIASED_QUALITY.
        gdi.SelectObject(self.dc, gdi.CreateFontW(-size, 0, 0, 0, 400, 0, 0, 0, 1, 0, 0, 3, 0, face))
        gdi.SetTextColor(self.dc, 0xFFFFFF)
        gdi.SetBkColor(self.dc, 0)
        self.height = self.extent('Ag')[1]
        # A 32-bit bitmap, top row first, that the text is drawn on in white and read back from.
        self.bits = handle()
        header = struct.pack('<IiiHHIIiiII', 40, Font.MAX_WIDTH, -self.height, 1, 32, 0, 0, 0, 0, 0, 0)
        gdi.SelectObject(self.dc, gdi.CreateDIBSection(self.dc, header, 0, ctypes.byref(self.bits), None, 0))

    def extent(self, string):
        size = (ctypes.c_long * 2)()
        self.gdi.GetTextExtentPoint32W(self.dc, string, len(string), ctypes.byref(size))
        return size[0], size[1]

    def width(self, string):
        return self.extent(string)[0]

    def draw(self, canvas, x, y, string, color):
        width = min(self.width(string), Font.MAX_WIDTH, canvas.width - x)
        self.gdi.PatBlt(self.dc, 0, 0, Font.MAX_WIDTH, self.height, 0x42)  # BLACKNESS
        self.gdi.TextOutW(self.dc, 0, 0, string, len(string))
        self.gdi.GdiFlush()
        pixels = ctypes.string_at(self.bits, Font.MAX_WIDTH * self.height * 4)
        for row_index in range(self.height):
            row = canvas.rows[y + row_index]
            lit = pixels[row_index * Font.MAX_WIDTH * 4:(row_index * Font.MAX_WIDTH + width) * 4:4]
            for offset in range(width):
                if lit[offset]:
                    row[x + offset] = color


def whole_percent(passed, total):
    """Rounded, but 100 only if everything passed and 0 only if nothing did."""
    if passed == total:
        return 100
    if passed == 0:
        return 0
    return min(99, max(1, round(100 * passed / total)))


def draw_bar(canvas, font, x, y, width, height, cell):
    """A cell is a percentage, 'grey', or None for no bar."""
    if cell == 'grey':
        canvas.fill(x, y, width, height, GREY)
    elif cell is not None:
        canvas.fill(x, y, width, height, RED)
        canvas.fill(x, y, round(width * cell / 100), height, GREEN)
        string = '%d%%' % cell
        font.draw(canvas, x + (width - font.width(string)) // 2, y + (height - font.height) // 2, string, PAPER)


ROW_HEIGHT, CELL_WIDTH, CELL_GAP, MARGIN = 11, 46, 2, 4
ROWS_PER_IMAGE = 50  # a taller image is scaled down by the page until it cannot be read


def draw_matrix(font, rows, names_width):
    """rows is [(name, [cell per phase])], under one row of column headings."""
    width = names_width + len(PHASES) * (CELL_WIDTH + CELL_GAP)
    canvas = Canvas(width, (len(rows) + 1) * ROW_HEIGHT)
    text_y = (ROW_HEIGHT - font.height) // 2
    canvas.fill(0, 0, width, ROW_HEIGHT, HEADING)
    font.draw(canvas, MARGIN, text_y, 'File', PAPER)
    for index, (_, heading, _, _) in enumerate(PHASES):
        x = names_width + index * (CELL_WIDTH + CELL_GAP)
        font.draw(canvas, x + (CELL_WIDTH - font.width(heading)) // 2, text_y, heading, PAPER)
    for row_index, (name, cells) in enumerate(rows):
        y = (row_index + 1) * ROW_HEIGHT
        if row_index % 2:
            canvas.fill(0, y, width, ROW_HEIGHT, STRIPE)
        font.draw(canvas, MARGIN, y + text_y, name, INK)
        for index, cell in enumerate(cells):
            draw_bar(canvas, font, names_width + index * (CELL_WIDTH + CELL_GAP), y + 1, CELL_WIDTH, ROW_HEIGHT - 2, cell)
    return canvas.png()


def draw_directories(rows):
    """The width every image has, and [(directory, [(image name, png)])], '' for the files in no directory."""
    font = Font('Tahoma', 9)
    directories = {}
    for name, cells in rows:
        directory, _, rest = name.rpartition('/') if name.count('/') < 2 else name.partition('/')
        directories.setdefault(directory, []).append((rest, cells))
    names_width = MARGIN + max(font.width(name) for group in directories.values() for name, _ in group) + MARGIN
    images = []
    for directory in sorted(directories, key=str.lower):
        group = directories[directory]
        parts = [group[start:start + ROWS_PER_IMAGE] for start in range(0, len(group), ROWS_PER_IMAGE)]
        images.append((directory, [('%s-%d' % (directory or 'Tests', index + 1), draw_matrix(font, part, names_width))
                                   for index, part in enumerate(parts)]))
    return names_width + len(PHASES) * (CELL_WIDTH + CELL_GAP), images


SUMMARY_ROW_HEIGHT = 28


def draw_summary(totals, width):
    """A bar per phase for all the files together. totals is per phase [passed, asserts, files with asserts]."""
    font = Font('Tahoma', 16)
    titles_width = MARGIN + max(font.width(title) for title, _, _, _ in PHASES) + 2 * MARGIN
    counts = ['%d / %d' % (passed, total) if testable else '%d' % total
              for (_, _, _, testable), (passed, total, _) in zip(PHASES, totals)]
    bar_width = width - titles_width - 2 * MARGIN - max(font.width(count) for count in counts) - MARGIN
    canvas = Canvas(width, len(PHASES) * SUMMARY_ROW_HEIGHT)
    text_y = (SUMMARY_ROW_HEIGHT - font.height) // 2
    for index, ((title, _, _, testable), (passed, total, _)) in enumerate(zip(PHASES, totals)):
        y = index * SUMMARY_ROW_HEIGHT
        font.draw(canvas, MARGIN, y + text_y, title, INK)
        cell = None if total == 0 else whole_percent(passed, total) if testable else 'grey'
        draw_bar(canvas, font, titles_width, y + 3, bar_width, SUMMARY_ROW_HEIGHT - 6, cell)
        font.draw(canvas, titles_width + bar_width + 2 * MARGIN, y + text_y, counts[index], INK)
    return canvas.png()

# --- Test results


def run_host(results_path):
    command = [os.path.join(ROOT, HOST), PROJECT, '-run=testcompare -sema -results=%s %s' % (results_path, TESTS)]
    print('Running', ' '.join(command))
    # The exit code is 1 when an assert fails or the two sides differ. The matrix is what shows that.
    exit_code = subprocess.run(command, cwd=ROOT, stdout=subprocess.DEVNULL).returncode
    if exit_code not in (0, 1) or not os.path.exists(results_path):
        sys.exit('The host ended with exit code %d and wrote no usable results.' % exit_code)


def read_results(results_path):
    """{file path: {macro: [passed, total]}}. An assert passes if the queries pass it and agree with Legacy."""
    files = {}
    current = None
    with open(results_path, encoding='utf-8') as results:
        for line in results:
            fields = line.rstrip('\n').split('\t')
            if fields[0] == 'F':
                current = files.setdefault(fields[1].replace('\\', '/'), {})
            elif fields[0] == 'A':
                counts = current.setdefault(fields[1], [0, 0])
                counts[0] += 1 if fields[5] == '1' and fields[6] == '1' else 0
                counts[1] += 1
    return files


def count_macros(path):
    """How often each assert macro is written in a file, comments left out. An estimate: it is not parsed."""
    with open(path, encoding='utf-8', errors='replace') as source:
        text = source.read()
    text = re.sub(r'<#.*?#>', '', text, flags=re.DOTALL)
    text = re.sub(r'#[^\n]*', '', text)
    names = [macro for _, _, macros, _ in PHASES for macro in macros]
    counts = dict.fromkeys(names, 0)
    for name in re.findall(r'(?<![\w.])(%s)(?!\w)' % '|'.join(sorted(names, key=len, reverse=True)), text):
        counts[name] += 1
    return counts


def build_rows(files, tests_root):
    """The rows for draw_matrix, and per phase [passed, asserts, files with asserts]."""
    rows = []
    totals = [[0, 0, 0] for _ in PHASES]
    for path in sorted(files, key=str.lower):
        ran = files[path]
        written = count_macros(path)
        cells = []
        for index, (_, _, macros, testable) in enumerate(PHASES):
            if testable:
                passed = sum(ran[macro][0] for macro in macros if macro in ran)
                total = sum(ran[macro][1] for macro in macros if macro in ran)
            else:
                passed, total = 0, sum(written[macro] for macro in macros)
            totals[index][0] += passed
            totals[index][1] += total
            totals[index][2] += 1 if total else 0
            cells.append(None if total == 0 else whole_percent(passed, total) if testable else 'grey')
        rows.append((os.path.relpath(path, tests_root).replace('\\', '/').replace('.versetest', ''), cells))
    return rows, totals

# --- Page


def build_page(num_files, totals, directories, blob_ids):
    """directories is what draw_directories returns. blob_ids maps an image name to its blob id."""
    now = datetime.datetime.now().strftime('%Y-%m-%d %H:%M')
    lines = [
        '# Test matrix',
        '',
        'Up: [Start here](./start-here.md).',
        '',
        '![All files](blob/%s)' % blob_ids['summary'],
        '',
        'The `.versetest` files of `%s`, run through the queries of VerseTestIncremental. Generated %s by `Scripts/TestMatrix.py`, which replaces this whole page on every run.' % (TESTS, now),
        '',
        '- A green and red bar: the share of the asserts for the phase that pass, green from the left. An assert passes if the queries pass it and agree with the Legacy compiler on it.',
        '- A semantic assert passes if the queries report the glitches the Legacy compiler does, in any order. One the queries do not run yet counts as not passing: its body makes packages or modules, or it is inside `toggle_compile_features`.',
        '- A grey bar: there are asserts for the phase, but the queries cannot run it yet.',
        '- No bar: the file has no asserts for the phase.',
        '',
        '## Totals',
        '',
        '| Phase | Asserts | Passing | Files with asserts |',
        '|:--|--:|--:|--:|',
    ]
    for (title, _, _, testable), (passed, total, phase_files) in zip(PHASES, totals):
        lines.append('| %s | %d | %s | %d |' % (title, total, passed if testable else '', phase_files))
    lines += [
        '',
        'For a phase the queries cannot run yet, the asserts are counted from the text of the file, so those counts are estimates.',
        '',
        '## Files',
        '',
        '%d files, a row each, by directory. `.versetest` is left off the names.' % num_files,
    ]
    for directory, images in directories:
        lines += ['', '### %s' % (directory or 'Tests'), '']
        lines += ['![%s](blob/%s)' % (name, blob_ids[name]) for name, _ in images]
    return '\n'.join(lines) + '\n'

# --- Leela


class Leela:
    def __init__(self, token, wiki_id):
        self.token = token
        self.wiki_id = wiki_id
        self.session = None
        self.next_id = 0
        self.rpc('initialize', {'protocolVersion': '2025-03-26', 'capabilities': {}, 'clientInfo': {'name': 'TestMatrix.py', 'version': '1'}})
        self.rpc('notifications/initialized', None, notification=True)

    def rpc(self, method, params, notification=False):
        message = {'jsonrpc': '2.0', 'method': method}
        if params is not None:
            message['params'] = params
        if not notification:
            self.next_id += 1
            message['id'] = self.next_id
        headers = {'Authorization': 'Bearer ' + self.token, 'Content-Type': 'application/json', 'Accept': 'application/json, text/event-stream'}
        if self.session:
            headers['Mcp-Session-Id'] = self.session
        request = urllib.request.Request(LEELA_URL, json.dumps(message).encode('utf-8'), headers)
        with urllib.request.urlopen(request) as response:
            self.session = response.headers.get('Mcp-Session-Id') or self.session
            text = response.read().decode('utf-8')
            is_stream = 'text/event-stream' in (response.headers.get('Content-Type') or '')
        if notification:
            return None
        if is_stream:
            text = [line[5:].strip() for line in text.splitlines() if line.startswith('data:')][-1]
        reply = json.loads(text)
        if 'error' in reply:
            sys.exit('Leela refused %s: %s' % (method, json.dumps(reply['error'])))
        return reply['result']

    def call(self, tool, arguments):
        arguments = dict(arguments, wiki_id=self.wiki_id, request_id=str(uuid.uuid4()))
        result = self.rpc('tools/call', {'name': 'leela_execute_tool', 'arguments': {'tool_name': tool, 'arguments': arguments}})
        text = ''.join(part.get('text', '') for part in result.get('content', []))
        if result.get('isError'):
            sys.exit('Leela refused %s: %s' % (tool, text))
        return result.get('structuredContent') or json.loads(text)

    def upload(self, name, data):
        """The same bytes are stored once, so an image that has not changed is not uploaded again."""
        blob = self.call('leela_initiate_blob_upload', {
            'size_bytes': len(data),
            'content_digest': hashlib.sha256(data).hexdigest(),
            'declared_filename': name.replace('/', '-') + '.png',
            'declared_mime': 'image/png',
            'display_name': 'Test matrix ' + name,
        })
        if blob['mode'] == 'put':
            urllib.request.urlopen(urllib.request.Request(blob['upload_url'], data, method='PUT')).close()
        elif blob['mode'] != 'ready':
            sys.exit('Leela wants the %s image uploaded as "%s", which this script cannot do.' % (name, blob['mode']))
        return blob['blob_id']

    def write_page(self, domain, body):
        now = datetime.datetime.now(datetime.timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ')
        return self.call('leela_write_page', {
            'page_id': PAGE_ID,
            'domain': domain,
            'slug': PAGE_ID,
            'frontmatter': {
                'id': PAGE_ID,
                'title': 'Test matrix',
                'summary': 'Which .versetest asserts pass through the VerseTestIncremental queries, per file and per compiler phase. Regenerated by Scripts/TestMatrix.py.',
                'created': PAGE_CREATED,
                'updated': now,
                'tags': ['tests'],
                'sources': [],
            },
            'body': body,
        })['page']['url']


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--results', help='a results file of an earlier `testcompare -results=`, instead of running the host')
    parser.add_argument('--out', help='where the page body and the images are written (default: a temporary directory)')
    parser.add_argument('--wiki', default=WIKI, help='the id of the Leela wiki to post to')
    parser.add_argument('--domain', default=DOMAIN, help='the domain of the wiki the page goes in')
    parser.add_argument('--blob-ids', help='without LEELA_API_TOKEN: a JSON file that maps the name of an image to its blob id')
    arguments = parser.parse_args()

    out = arguments.out or tempfile.mkdtemp(prefix='TestMatrix')
    os.makedirs(out, exist_ok=True)
    results_path = arguments.results
    if not results_path:
        results_path = os.path.abspath(os.path.join(out, 'results.tsv')).replace('\\', '/')
        run_host(results_path)
    files = read_results(results_path)
    rows, totals = build_rows(files, os.path.join(ROOT, TESTS))

    token = os.environ.get('LEELA_API_TOKEN')
    leela = Leela(token, arguments.wiki) if token else None
    blob_ids = json.load(open(arguments.blob_ids)) if arguments.blob_ids else {}
    width, directories = draw_directories(rows)
    images = [('summary', draw_summary(totals, width))] + [image for _, group in directories for image in group]
    for name, data in images:
        with open(os.path.join(out, name.replace('/', '-') + '.png'), 'wb') as image_file:
            image_file.write(data)
        if leela:
            blob_ids[name] = leela.upload(name, data)
        else:
            blob_ids.setdefault(name, '{%s}' % name)

    body = build_page(len(files), totals, directories, blob_ids)
    body_path = os.path.join(out, 'test-matrix.md')
    with open(body_path, 'w', encoding='utf-8', newline='\n') as body_file:
        body_file.write(body)
    print('%d files, %d images, page body: %s' % (len(files), len(images), body_path))

    if leela:
        print('Posted:', leela.write_page(arguments.domain, body))
    else:
        print('Not posted: LEELA_API_TOKEN is not set.')


if __name__ == '__main__':
    main()
