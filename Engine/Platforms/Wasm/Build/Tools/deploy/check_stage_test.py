# Copyright Epic Games, Inc. All Rights Reserved.
"""Tests for check_stage.py's page-tag rules on a small synthetic stage:
  python check_stage_test.py
A tier's late .ucas ("tier" with "late") below Content/TierPaks or in Content/Paks passes; a "tier" outside forward, deferred and
desktop fails; "tier" without "late" on a Content/Paks file fails; a Content/TierPaks file tagged with another tier fails; a late file split into "parts" fails."""
import hashlib
import json
import os
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import check_stage  # noqa: E402

FAILED = []


def write(stage, rel, data=b'x' * 64):
    path = os.path.join(stage, *rel.split('/'))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as f:
        f.write(data)
    return {'path': '/' + rel, 'url': rel, 'size': len(data), 'sha1': hashlib.sha1(data).hexdigest()}


def make_stage(stage, extra):
    write(stage, 'index.html', b'<html><head><meta name="ue-project" content="Game"></head></html>')
    entries = [write(stage, 'Game/Content/Paks/pakchunk0-Wasm.ucas'), write(stage, 'Game/Content/Paks/pakchunk1-Wasm.ucas')]
    entries[1]['late'] = True
    write(stage, 'Game/Binaries/Wasm/Game.js')
    write(stage, 'Game/Binaries/Wasm/Game.wasm')
    for rel, tags in extra:
        e = write(stage, rel)
        e.update(tags)
        entries.append(e)
    for name in ('wasm-manifest.json', 'wasm-cache.json'):
        listed = [dict(e, br=0) if name == 'wasm-cache.json' else e for e in entries]
        with open(os.path.join(stage, name), 'w', encoding='utf-8') as f:
            json.dump(listed, f)


def tag_checks(extra):
    with tempfile.TemporaryDirectory() as stage:
        make_stage(stage, extra)
        r = check_stage.check(stage)
    return [c for c in r['checks'] if '"late"' in c['check'] or '"tier"' in c['check'] or '"cold"' in c['check']]


def expect(name, extra, want):
    checks = tag_checks(extra)
    ok = all(c['pass'] for c in checks) == want and checks
    print(('pass ' if ok else 'FAIL ') + name + ('' if ok else ': ' + '; '.join(c['check'] for c in checks if not c['pass'])))
    if not ok:
        FAILED.append(name)


expect('a tier container and a tier-tagged late .ucas below Content/TierPaks pass',
       [('Game/Content/TierPaks/forward/Paks/pakchunk98-Wasm.ucas', {'tier': 'forward'}),
        ('Game/Content/TierPaks/forward/Paks/pakchunk5-Wasm.ucas', {'tier': 'forward', 'late': True})], True)
expect('a "tier" outside forward, deferred and desktop fails',
       [('Game/Binaries/Wasm/Game.wasm.extra', {'tier': 'SM5'})], False)
expect('a tier-tagged late .ucas in Content/Paks passes (the page loads it after ready for that tier only)',
       [('Game/Content/Paks/pakchunk5-Wasm.ucas', {'tier': 'forward', 'late': True})], True)
expect('a desktop-tagged late .ucas of a suffixed chunk (pakchunk1sm5) in Content/Paks passes',
       [('Game/Content/Paks/pakchunk1sm5-Wasm.ucas', {'tier': 'desktop', 'late': True})], True)
expect('"tier" without "late" on a Content/Paks file fails',
       [('Game/Content/Paks/pakchunk2-Wasm.ucas', {'tier': 'forward'})], False)
expect('a Content/TierPaks file without its tier fails',
       [('Game/Content/TierPaks/deferred/Paks/pakchunk97-Wasm.ucas', {'tier': 'forward'})], False)
expect('a tier cold container: cold on all its files, late on its .ucas',
       [('Game/Content/TierPaks/forward/Cold/Paks/pakchunk96-Wasm.ucas', {'tier': 'forward', 'cold': True, 'late': True}),
        ('Game/Content/TierPaks/forward/Cold/Paks/pakchunk96-Wasm.utoc', {'tier': 'forward', 'cold': True})], True)
expect('"cold" outside a tier cold container fails',
       [('Game/Content/TierPaks/forward/Paks/pakchunk98-Wasm.ucas', {'tier': 'forward', 'cold': True})], False)
expect('a cold container file without "cold" fails',
       [('Game/Content/TierPaks/deferred/Cold/Paks/pakchunk95-Wasm.utoc', {'tier': 'deferred'})], False)
expect('a late file split into "parts" fails (the page reads a late file before its release as ranges of its own url)',
       [('Game/Content/Paks/pakchunk3-Wasm.ucas', {'late': True, 'parts': [{'url': 'Game/Content/Paks/pakchunk3-Wasm.ucas.0', 'sha1': '0'}]})], False)
expect('a start-up file split into "parts" passes',
       [('Game/Content/Paks/pakchunk0-Wasm.utoc', {'parts': [{'url': 'Game/Content/Paks/pakchunk0-Wasm.utoc.0', 'sha1': '0'}]})], True)
print('all passed' if not FAILED else f'{len(FAILED)} FAILED')
sys.exit(1 if FAILED else 0)
