#!/usr/bin/env python3
# Copyright Epic Games, Inc. All Rights Reserved.
"""Check a packaged Wasm stage (UAT BuildCookRun -platform=Wasm ... -package) before anyone serves or deploys it:
  - every wasm-manifest.json and wasm-cache.json entry exists with its size and sha1
  - the page tags UAT writes are consistent: "late" only on a later or optional chunk's container or a .pak in Content/Paks (and on
    every later chunk's container there), or on a tier's .ucas below Content/TierPaks; "tier" on every file of a tier's container
    folder (Content/TierPaks/<tier>/Paks/, its tier), in Content/Paks only on a late .ucas, else only on a loose file, always forward,
    deferred or desktop; both lists agree
  - every .br sits beside its file, is smaller and not older; wasm-cache.json's "br" matches the .br size
  - no debug files in the public folder; "<stage>-Debug" holds them
  - index.html carries no %UE_ token and names a project that has Binaries/Wasm/<Project>*.js and .wasm
  - the page files and UECommandLine.txt are present
  - release_scan.py finds nothing that would go public

    python check_stage.py <stage>/Wasm [--json report.json]

Exit 0 when every check passes, 1 otherwise. Stdlib only.
"""
import argparse
import hashlib
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import release_scan  # noqa: E402

# The page reads UAT's tags (WasmPlatform.Automation.cs IsLate, TierOf), never chunk numbers: what may carry them
LATE_OK = re.compile(r'/Content/Paks/(?:[^/]+/)?(?:pakchunk(?:[0-9]*[1-9][0-9]*[^-/]*|[0-9]+[^-/]+)-[^/]*\.ucas|pakchunk[0-9]+(?:_s[0-9]+)?-[^/]*\.pak)$', re.I)
# a later or suffixed chunk's container in Content/Paks: the page loads it late, never as start-up data
LATER = re.compile(r'/Content/Paks/(?:[^/]+/)?pakchunk(?:[0-9]*[1-9][0-9]*[^-/]*|[0-9]+(?!_s[0-9]+-)[^-/]+)-[^/]*\.ucas$', re.I)
# a mobile tier's shader container, outside the boot-time pak scan (UAT MoveTierContainers; the WebGPU RHI mounts the running tier's)
TIER_FOLDER = re.compile(r'/Content/TierPaks/([^/]+)/', re.I)
# a tier's cold container (UAT MoveTierCold): every file tagged cold, its .ucas late; "cold" nowhere else
COLD = re.compile(r'/Content/TierPaks/[^/]+/Cold/Paks/', re.I)
COLD_LATE = re.compile(r'/Content/TierPaks/[^/]+/Cold/Paks/(?:[^/]+/)?[^/]+\.ucas$', re.I)
# a late container of one tier (a .ucas below Content/TierPaks/<tier>): the page loads it after ready for that tier only (sw.js
# prefetchLate)
LATE_TIER = re.compile(r'/Content/TierPaks/[^/]+/(?:[^/]+/)*[^/]+\.ucas$', re.I)
TIERS = ('forward', 'deferred', 'desktop')
PAGE = ('index.html', 'sw.js', 'wasm-loader.js', 'wasm-play.js', 'wasm-compat.js', 'wasm-harness.js', 'wasm-prewarm.js', '_headers',
        'wasm-manifest.json', 'wasm-cache.json', 'UECommandLine.txt')


def sha1(path):
    h = hashlib.sha1()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


def check(stage):
    results = []

    def add(ok, what):
        results.append({'pass': bool(ok), 'check': what})

    for name in PAGE:
        add(os.path.isfile(os.path.join(stage, name)), f'{name} is staged')
    html = open(os.path.join(stage, 'index.html'), encoding='utf-8').read() if os.path.isfile(os.path.join(stage, 'index.html')) else ''
    tokens = sorted(set(re.findall(r'%UE_[A-Z_]+%', html)))
    add(not tokens, 'index.html has no %UE_ token left ' + ' '.join(tokens))
    m = re.search(r'<meta name="ue-project" content="([^"]*)"', html)
    project = m.group(1) if m else ''
    binaries = os.path.join(stage, project, 'Binaries', 'Wasm')
    found = os.listdir(binaries) if project and os.path.isdir(binaries) else []
    add(any(f.endswith('.js') for f in found) and any(f.endswith('.wasm') for f in found),
        f'ue-project "{project}" has its .js and .wasm in {project}/Binaries/Wasm ({", ".join(sorted(found)[:4])})')

    tags = {}
    # the layout staging recorded when it built the paks (UAT WasmPakLayout.json): exactly the recorded late text pak's .pak is late
    record, late_text = None, None
    for root, _d, names in os.walk(stage):
        if 'WasmPakLayout.json' in names and root.replace('\\', '/').endswith('/Content/Paks'):
            record = json.load(open(os.path.join(root, 'WasmPakLayout.json'), encoding='utf-8'))
            late_text = record.get('lateText')
    for list_name in ('wasm-manifest.json', 'wasm-cache.json'):
        path = os.path.join(stage, list_name)
        if not os.path.isfile(path):
            continue
        entries = json.load(open(path, encoding='utf-8'))
        bad_size, bad_sha, missing, bad_late, bad_br, bad_tier, untagged, bad_cold = [], [], [], [], [], [], [], []
        split_late = []
        tags[list_name] = {}
        for i, e in enumerate(entries):
            # an entry without a url or size (a hand-made or partial stage) is a failed check, not a traceback
            url = e.get('url') if isinstance(e, dict) else None
            if not isinstance(url, str) or not url:
                missing.append(f'entry {i} (no url in the entry)')
                continue
            # a file split into "parts" (a host's per-file limit) is hosted only as its parts, and the page reads a late file before
            # its release as ranges of its own url: until the list records where each part starts, a late file must not be split
            if e.get('late') and e.get('parts'):
                split_late.append(url)
            f = os.path.join(stage, url.replace('/', os.sep))
            if not os.path.isfile(f):
                missing.append(url)
                continue
            if not isinstance(e.get('size'), int):
                bad_size.append(f'{url} (no size in the entry)')
            elif os.path.getsize(f) != e['size']:
                bad_size.append(url)
            if e.get('sha1') and sha1(f) != e['sha1']:
                bad_sha.append(url)
            tags[list_name][url] = (bool(e.get('late')), e.get('tier'))
            if e.get('late') and not (LATE_OK.search('/' + url) or LATE_TIER.search('/' + url)):
                bad_late.append(url)
            pak = re.search(r'/Content/Paks/(?:[^/]+/)?(pakchunk[0-9]+)-[^/]*\.pak$', '/' + url, re.I)
            if record is not None and pak and bool(e.get('late')) != (late_text is not None and pak.group(1).lower() == late_text.lower()):
                bad_late.append(url)
            if LATER.search('/' + url) and not e.get('late'):
                untagged.append(url)
            cold = bool(COLD.search('/' + url))
            if bool(e.get('cold')) != cold or (cold and bool(e.get('late')) != bool(COLD_LATE.search('/' + url))):
                bad_cold.append(url)
            tier = e.get('tier')
            folder = TIER_FOLDER.search('/' + url)
            # (a late .ucas in Content/Paks may carry a tier too: the page loads it after ready for that tier only, sw.js prefetchLate)
            paks_tier = '/Content/Paks/' in '/' + url and not (e.get('late') and url.lower().endswith('.ucas'))
            if (folder and tier != folder.group(1)) or (tier is not None and (tier not in TIERS or paks_tier)):
                bad_tier.append(url)
            if list_name == 'wasm-cache.json' and e.get('br'):
                b = f + '.br'
                if not os.path.isfile(b) or os.path.getsize(b) != e['br']:
                    bad_br.append(url)
        add(not missing, f'{list_name}: every listed file exists ({len(entries)} entries){" missing " + ", ".join(missing[:3]) if missing else ""}')
        add(not bad_size, f'{list_name}: sizes match{" " + ", ".join(bad_size[:3]) if bad_size else ""}')
        add(not bad_sha, f'{list_name}: sha1s match{" " + ", ".join(bad_sha[:3]) if bad_sha else ""}')
        add(not bad_late, f'{list_name}: "late" only on later or optional chunk containers and paks in Content/Paks, or a tier .ucas in Content/TierPaks{" " + ", ".join(bad_late[:3]) if bad_late else ""}')
        add(not bad_tier, f'{list_name}: "tier" on every Content/TierPaks/<tier> file (its tier), else only on a loose file or a late .ucas in Content/Paks, with a known tier (forward, deferred, desktop){" " + ", ".join(bad_tier[:3]) if bad_tier else ""}')
        add(not bad_cold, f'{list_name}: "cold" exactly on the files of a tier cold container (Content/TierPaks/<tier>/Cold/Paks), its .ucas late{" " + ", ".join(bad_cold[:3]) if bad_cold else ""}')
        add(not split_late, f'{list_name}: no "late" file is split into "parts"{" " + ", ".join(split_late[:3]) if split_late else ""}')
        add(not untagged, f'{list_name}: every later or suffixed chunk container in Content/Paks is late{" " + ", ".join(untagged[:3]) if untagged else ""}')
        if list_name == 'wasm-cache.json':
            add(not bad_br, f'wasm-cache.json "br" matches the .br files{" " + ", ".join(bad_br[:3]) if bad_br else ""}')
    if len(tags) == 2:
        a, b = tags['wasm-manifest.json'], tags['wasm-cache.json']
        differ = sorted(u for u in set(a) & set(b) if a[u] != b[u])
        add(not differ, f'wasm-manifest.json and wasm-cache.json carry the same "late" and "tier" tags{" " + ", ".join(differ[:3]) if differ else ""}')

    orphans, bigger, older, debug = [], [], [], []
    for root, _d, names in os.walk(stage):
        for n in names:
            p = os.path.join(root, n)
            rel = os.path.relpath(p, stage).replace('\\', '/')
            if n.endswith('.br'):
                raw = p[:-3]
                if not os.path.isfile(raw):
                    orphans.append(rel)
                elif os.path.getsize(p) >= os.path.getsize(raw):
                    bigger.append(rel)
                elif os.path.getmtime(p) < os.path.getmtime(raw):
                    older.append(rel)
            if n.endswith('.js.symbols') or (root == stage and n.startswith('Manifest_') and n.endswith('.txt')):
                debug.append(rel)
    add(not orphans, f'no orphan .br{" " + ", ".join(orphans[:3]) if orphans else ""}')
    add(not bigger, f'every .br is smaller than its file{" " + ", ".join(bigger[:3]) if bigger else ""}')
    add(not older, f'no .br older than its file{" " + ", ".join(older[:3]) if older else ""}')
    add(not debug, f'no debug files in the public folder{" " + ", ".join(debug[:3]) if debug else ""}')
    debug_dir = stage.rstrip('\\/') + '-Debug'
    add(os.path.isdir(debug_dir), f'debug files are in {os.path.basename(debug_dir)}')

    scan = release_scan.scan(stage, deny_hosts=sorted(release_scan.default_hosts()))
    add(not scan['findings'], f"release scan: {len(scan['findings'])} findings, {len(scan['warnings'])} warnings")
    return {'stage': os.path.abspath(stage), 'checks': results, 'scan': scan, 'pass': all(r['pass'] for r in results)}


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('stage')
    ap.add_argument('--json')
    a = ap.parse_args()
    if not os.path.isdir(a.stage):
        ap.print_usage()
        return 2
    r = check(a.stage)
    for c in r['checks']:
        print(('pass ' if c['pass'] else 'FAIL ') + c['check'])
    print(release_scan.report_text(r['scan']))
    if a.json:
        with open(a.json, 'w', encoding='utf-8', newline='\n') as f:
            json.dump(r, f, indent=1)
    print('all passed' if r['pass'] else 'FAILED')
    return 0 if r['pass'] else 1


if __name__ == '__main__':
    sys.exit(main())
