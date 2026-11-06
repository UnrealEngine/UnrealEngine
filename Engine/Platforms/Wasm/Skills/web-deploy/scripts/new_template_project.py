#!/usr/bin/env python3
# Copyright Epic Games, Inc. All Rights Reserved.
"""Make a new Blueprint project from a stock template without the editor, the way the New Project dialog does
(GameProjectUtils::CreateProject for a template, Desktop / Maximum quality), so a template can be built, cooked and staged for
the web by scripts and agents:

  1. copy Templates/<template> without its FoldersToIgnore and FilesToIgnore (TemplateDefs.ini), renaming files and replacing
     text by its FilenameReplacements and ReplacementsInFiles (%TEMPLATENAME% -> the new name)
  2. copy every SharedContentPacks entry from Templates/TemplateResources/<detail>/<MountName>/Content into Content/<MountName>
     (FFeaturePackContentSource::CopyAdditionalFilesToFolder; detail = EditDetailLevelPreference when the pack offers it),
     then the packs of the --variant the dialog's variant picker would add (TemplateDefs Variants, e.g. Combat or All)
  3. write the config values a new project gets (AddHardwareConfigValues, AddLumenConfigValues without disabling static
     lighting, AddRaytracingConfigValues, AddSubstrateConfigValues, AddNewProjectDefaultShadowConfigValues,
     AddPostProcessingConfigValues, AddUserInterfaceGameConfigValues, a new ProjectID): Substrate and Lumen on, as the dialog
  4. write <name>.uproject with the template's plugin list
  The project targets both web mobile tiers: the forward tier, always cooked, and the mobile deferred tier
  ([/Script/WasmTargetPlatform.WasmTargetSettings] bTargetMobileDeferredTier=True; --forward-only writes False).
  Options: --desktop-tier also sets bTargetDesktopTier=True (the web's SM5 tier, experimental, is cooked beside the mobile
  tiers); --web-setting KEY=VALUE adds more keys to that section; --web-ready keeps plugins the
  web cannot run off for Wasm only (PlatformDenyList in the .uproject: OnlineSubsystemUtils and OnlineSubsystemNull, since
  online subsystems do not run in the browser; libOpus, which Voice links, ships prebuilt for the web).

    python new_template_project.py --template TP_ThirdPersonBP --out <folder>/<Name> [--engine-root <root>] [--forward-only]
                                   [--desktop-tier] [--variant <Name>] [--detail High|Standard] [--web-setting Key=Value ...] [--web-ready]
                                   [--force]
    python new_template_project.py --template TP_ThirdPersonBP --list-variants

C++ templates (a Source folder) are refused: their projects need the editor's code generation. Stdlib only; runs with the
engine's own Python (Engine/Binaries/ThirdParty/Python3/Win64/python.exe). Exit 0 done, 1 failed, 2 usage.
"""
import argparse
import json
import os
import re
import shutil
import sys
import uuid

HERE = os.path.dirname(os.path.abspath(__file__))
# <root>/Engine/Platforms/Wasm/Skills/web-deploy/scripts
DEFAULT_ROOT = os.path.normpath(os.path.join(HERE, *[os.pardir] * 6))
TEXT_EXTENSIONS = ('.ini', '.cpp', '.h', '.cs', '.json', '.txt')


def read_text(path):
    raw = open(path, 'rb').read()
    return raw.decode('utf-8-sig'), raw.startswith(b'\xef\xbb\xbf')


def write_text(path, text, bom=False):
    """CRLF, as the template's files are (Perforce text files)."""
    data = text.replace('\r\n', '\n').replace('\n', '\r\n').encode('utf-8')
    with open(path, 'wb') as f:
        f.write((b'\xef\xbb\xbf' if bom else b'') + data)


def parse_struct_list(value):
    """(Extensions=("cpp","h"),From="x",To="y",bCaseSensitive=true) -> dict (enough for TemplateDefs' entries)."""
    out = {}
    m = re.search(r'Extensions=\(([^)]*)\)', value)
    if m:
        out['Extensions'] = [e.strip().strip('"') for e in m.group(1).split(',') if e.strip()]
    for key in ('From', 'To', 'MountName'):
        m = re.search(key + r'="([^"]*)"', value)
        if m:
            out[key] = m.group(1)
    m = re.search(r'bCaseSensitive=(\w+)', value)
    out['bCaseSensitive'] = bool(m and m.group(1).lower() == 'true')
    m = re.search(r'DetailLevels=\(([^)]*)\)', value)
    if m:
        out['DetailLevels'] = [d.strip().strip('"') for d in m.group(1).split(',') if d.strip()]
    return out


def split_groups(value):
    """The top-level parenthesised groups of '(a,(b)),(c)' -> ['(a,(b))', '(c)'] (quoted text may hold parentheses)."""
    groups, depth, start, quoted = [], 0, None, False
    for i, ch in enumerate(value):
        if ch == '"':
            quoted = not quoted
        elif quoted:
            continue
        elif ch == '(':
            if depth == 0:
                start = i
            depth += 1
        elif ch == ')':
            depth -= 1
            if depth == 0 and start is not None:
                groups.append(value[start:i + 1])
    return groups


def parse_variant(value):
    """(Name="Combat",LocalizedDisplayNames=(...),SharedContentPacks=((DetailLevels=(Standard),MountName="X"),...)) -> dict."""
    name = re.match(r'\(\s*Name="?([^",)]*)"?', value)
    packs = []
    m = re.search(r'SharedContentPacks=\(', value)
    if m:
        inner = split_groups(value[m.end() - 1:])
        packs = [parse_struct_list(g) for g in split_groups(inner[0][1:-1])] if inner else []
    return {'Name': name.group(1) if name else '', 'SharedContentPacks': [p for p in packs if 'MountName' in p]}


def template_defs(path):
    text, _ = read_text(path)
    defs = {'FoldersToIgnore': [], 'FilesToIgnore': [], 'FilenameReplacements': [], 'ReplacementsInFiles': [],
            'SharedContentPacks': [], 'Variants': [], 'EditDetailLevelPreference': 'High'}
    for line in text.splitlines():
        line = line.strip()
        if not line or line.startswith(';') or '=' not in line:
            continue
        key, value = line.split('=', 1)
        if key in ('FoldersToIgnore', 'FilesToIgnore'):
            defs[key].append(value.strip().strip('"'))
        elif key in ('FilenameReplacements', 'ReplacementsInFiles', 'SharedContentPacks'):
            defs[key].append(parse_struct_list(value))
        elif key == 'Variants':
            defs[key].append(parse_variant(value.strip()))
        elif key == 'EditDetailLevelPreference':
            defs[key] = value.strip().strip('"')
    return defs


def expand(token, template, name):
    return (token.replace('%TEMPLATENAME_UPPERCASE%', template.upper()).replace('%TEMPLATENAME_LOWERCASE%', template.lower())
            .replace('%TEMPLATENAME%', template).replace('%PROJECTNAME_UPPERCASE%', name.upper())
            .replace('%PROJECTNAME_LOWERCASE%', name.lower()).replace('%PROJECTNAME%', name))


def replace(text, rule, template, name):
    src, dst = expand(rule['From'], template, name), expand(rule['To'], template, name)
    if rule.get('bCaseSensitive'):
        return text.replace(src, dst)
    return re.sub(re.escape(src), lambda m: dst, text, flags=re.I)


class Ini:
    """Line-preserving ini edits: set a key in a section (replace or only when absent), adding the section if needed."""

    def __init__(self, path):
        self.path = path
        self.lines = read_text(path)[0].splitlines() if os.path.isfile(path) else []

    def _section(self, section):
        start = None
        for i, line in enumerate(self.lines):
            if line.strip() == f'[{section}]':
                start = i
                break
        if start is None:
            if self.lines and self.lines[-1].strip():
                self.lines.append('')
            self.lines += [f'[{section}]']
            return len(self.lines) - 1, len(self.lines)
        end = start + 1
        while end < len(self.lines) and not self.lines[end].lstrip().startswith('['):
            end += 1
        while end > start + 1 and not self.lines[end - 1].strip():
            end -= 1
        return start, end

    def set(self, section, key, value, replace_existing=True):
        start, end = self._section(section)
        bare = key.lstrip('+-!.')
        for i in range(start + 1, end):
            k = self.lines[i].split('=', 1)[0].strip()
            if k == key or (k == bare and key == bare):
                if replace_existing:
                    self.lines[i] = f'{key}={value}'
                return
        self.lines.insert(end, f'{key}={value}')

    def save(self):
        os.makedirs(os.path.dirname(self.path), exist_ok=True)
        write_text(self.path, '\n'.join(self.lines) + '\n')


R = '/Script/Engine.RendererSettings'
# GameProjectUtils.cpp (Release-5.8): (file, section, key, value, replace existing) in the order CreateProjectFromTemplate adds
NEW_PROJECT_VALUES = [
    ('DefaultEngine.ini', '/Script/HardwareTargeting.HardwareTargetingSettings', 'TargetedHardwareClass', 'Desktop', True),
    ('DefaultEngine.ini', '/Script/HardwareTargeting.HardwareTargetingSettings', 'DefaultGraphicsPerformance', 'Maximum', True),
    ('DefaultEngine.ini', R, 'r.GenerateMeshDistanceFields', 'True', True),
    ('DefaultEngine.ini', R, 'r.DynamicGlobalIlluminationMethod', '1', True),
    ('DefaultEngine.ini', R, 'r.ReflectionMethod', '1', True),
    ('DefaultEngine.ini', '/Script/WindowsTargetPlatform.WindowsTargetSettings', 'DefaultGraphicsRHI', 'DefaultGraphicsRHI_DX12', False),
    ('DefaultEngine.ini', R, 'r.SkinCache.CompileShaders', 'True', False),
    ('DefaultEngine.ini', R, 'r.RayTracing', 'True', False),
    ('DefaultEngine.ini', R, 'r.RayTracing.RayTracingProxies.ProjectEnabled', 'True', False),
    ('DefaultEngine.ini', R, 'r.Substrate', 'True', False),
    ('DefaultEngine.ini', R, 'r.Substrate.ProjectGBufferFormat', '0', False),
    ('DefaultEngine.ini', R, 'r.Shadow.Virtual.Enable', '1', True),
    ('DefaultEngine.ini', R, 'r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange', 'True', False),
    ('DefaultEngine.ini', R, 'r.DefaultFeature.LocalExposure.HighlightContrastScale', '0.8', False),
    ('DefaultEngine.ini', R, 'r.DefaultFeature.LocalExposure.ShadowContrastScale', '0.8', False),
    ('DefaultGame.ini', 'ConsoleVariables', 'CommonUI.CheckKeyboardFocusAndParentage', '1', True),
    ('DefaultGame.ini', 'ConsoleVariables', 'CommonUI.DisallowUserFocusedWidgetForPendingFocusRecipient', '1', True),
    ('DefaultGame.ini', 'ConsoleVariables', 'CommonUI.FallbackToDesiredOnAutoRestoreFailure', '1', True),
]
WEB_SECTION = '/Script/WasmTargetPlatform.WasmTargetSettings'
# plugins enabled by default that the web cannot run (--web-ready): online subsystems do not run in the browser
WEB_DENY_PLUGINS = ['OnlineSubsystemUtils', 'OnlineSubsystemNull']


def walk(top):
    """os.walk that fails on any directory it cannot read: a skipped folder would silently drop files (a World Partition
    map's one-file-per-actor assets) from the new project."""
    def fail(error):
        raise SystemExit(f'cannot read {error.filename}: {error.strerror or error}')
    return os.walk(top, onerror=fail)


def ignored(rel, defs, template, name):
    parts = rel.split('/')
    if any(parts[0] == expand(f, template, name) for f in defs['FoldersToIgnore']):
        return True
    return any(rel.lower() == expand(f, template, name).lower() for f in defs['FilesToIgnore'])


def create(root, template, out, detail=None, desktop_tier=False, web_settings=(), force=False, web_ready=False, variant=None,
           mobile_deferred_tier=True):
    src = os.path.join(root, 'Templates', template)
    # the dialog takes the folder's .uproject whatever its name (TP_UEIntro_BP holds UEIntro.uproject); %TEMPLATENAME% is
    # that file's base name
    found = sorted(f for f in os.listdir(src) if f.lower().endswith('.uproject')) if os.path.isdir(src) else []
    source_uproject = template + '.uproject' if template + '.uproject' in found else (found[0] if len(found) == 1 else None)
    if source_uproject is None:
        raise SystemExit(f'no template {src}' + (f' (several .uproject files: {", ".join(found)})' if found else ''))
    tname = os.path.splitext(source_uproject)[0]
    if os.path.isdir(os.path.join(src, 'Source')):
        raise SystemExit(f'{template} is a C++ template: create it in the editor (code generation)')
    name = os.path.basename(os.path.normpath(out))
    if not re.match(r'^[A-Za-z][A-Za-z0-9_]{0,19}$', name):
        raise SystemExit(f"'{name}' is not a project name the editor accepts (a letter, then letters, digits or _; 20 at most)")
    defs = template_defs(os.path.join(src, 'Config', 'TemplateDefs.ini'))
    detail = detail or defs['EditDetailLevelPreference']
    variant_packs = []
    if variant is not None:
        if not variant.strip():
            raise SystemExit(f"--variant needs a name (variants of {template}: {', '.join(v['Name'] for v in defs['Variants']) or 'none'})")
        # GameProjectUtils::CreateProjectFromTemplate: the chosen variant's packs are inserted after the template's own
        chosen = next((v for v in defs['Variants'] if v['Name'].lower() == variant.lower()), None)
        if chosen is None:
            raise SystemExit(f"{template} has no variant '{variant}' (variants: {', '.join(v['Name'] for v in defs['Variants']) or 'none'})")
        variant_packs = chosen['SharedContentPacks']
    # every refusal comes before an existing project is replaced (--force)
    for pack in defs['SharedContentPacks'] + variant_packs:
        levels = pack.get('DetailLevels') or [detail]
        level = detail if detail in levels else levels[0]
        if not os.path.isdir(os.path.join(root, 'Templates', 'TemplateResources', level, pack['MountName'], 'Content')):
            raise SystemExit(f"shared pack {pack['MountName']} ({level}) missing under Templates/TemplateResources")
    if os.path.exists(out):
        if not force:
            raise SystemExit(f'{out} exists (--force replaces it)')
        shutil.rmtree(out)
    copied = 0
    for dirpath, _, files in walk(src):
        for f in files:
            rel = os.path.relpath(os.path.join(dirpath, f), src).replace('\\', '/')
            if ignored(rel, defs, tname, name):
                continue
            dest_rel = rel
            for rule in defs['FilenameReplacements']:
                if os.path.splitext(f)[1].lstrip('.').lower() in [e.lower() for e in rule.get('Extensions', [])]:
                    dest_rel = replace(dest_rel, rule, tname, name)
            dest = os.path.join(out, dest_rel)
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            ext = os.path.splitext(f)[1].lstrip('.').lower()
            rules = [r for r in defs['ReplacementsInFiles'] if ext in [e.lower() for e in r.get('Extensions', [])]]
            if rules:
                text, bom = read_text(os.path.join(dirpath, f))
                for rule in rules:
                    text = replace(text, rule, tname, name)
                with open(dest, 'wb') as fh:   # keep the file's own line endings
                    fh.write((b'\xef\xbb\xbf' if bom else b'') + text.encode('utf-8'))
            else:
                shutil.copyfile(os.path.join(dirpath, f), dest)
            os.chmod(dest, 0o666)
            copied += 1
    packs = []
    for pack in defs['SharedContentPacks'] + variant_packs:
        mount = pack['MountName']
        levels = pack.get('DetailLevels') or [detail]
        level = detail if detail in levels else levels[0]
        content = os.path.join(root, 'Templates', 'TemplateResources', level, mount, 'Content')
        if not os.path.isdir(content):
            raise SystemExit(f'shared pack {mount} ({level}) missing: {content}')
        n = 0
        # FFeaturePackContentSource::CopyAdditionalFilesToFolder: <pack>/Content/X -> Content/<mount>/X, and the pack's
        # one-file-per-actor folders <pack>/__ExternalActors__/X and __ExternalObjects__/X -> Content/__External...__/<mount>/X
        # (the variant maps are World Partition maps whose actors live there)
        pack_root = os.path.dirname(content)
        for src_dir, dest_dir in [(content, os.path.join(out, 'Content', mount))] + [
                (os.path.join(pack_root, ext), os.path.join(out, 'Content', ext, mount))
                for ext in ('__ExternalActors__', '__ExternalObjects__')]:
            if not os.path.isdir(src_dir):
                continue  # a pack without one-file-per-actor folders
            for dirpath, _, files in walk(src_dir):
                for f in files:
                    dest = os.path.join(dest_dir, os.path.relpath(os.path.join(dirpath, f), src_dir))
                    os.makedirs(os.path.dirname(dest), exist_ok=True)
                    shutil.copyfile(os.path.join(dirpath, f), dest)
                    os.chmod(dest, 0o666)
                    n += 1
        packs.append(f'{mount} ({level}, {n} files)')
        copied += n
    inis = {}
    for file, section, key, value, rep in NEW_PROJECT_VALUES:
        inis.setdefault(file, Ini(os.path.join(out, 'Config', file))).set(section, key, value, rep)
    pid = uuid.uuid4().hex.upper()
    inis.setdefault('DefaultGame.ini', Ini(os.path.join(out, 'Config', 'DefaultGame.ini'))).set(
        '/Script/EngineSettings.GeneralProjectSettings', 'ProjectID', pid, True)
    engine = inis.setdefault('DefaultEngine.ini', Ini(os.path.join(out, 'Config', 'DefaultEngine.ini')))
    # the engine cooks the mobile deferred tier by default (BaseWasmEngine.ini), so --forward-only has to write False
    engine.set(WEB_SECTION, 'bTargetMobileDeferredTier', 'True' if mobile_deferred_tier else 'False', True)
    if desktop_tier:
        engine.set(WEB_SECTION, 'bTargetDesktopTier', 'True', True)
    for kv in web_settings:
        k, _, v = kv.partition('=')
        engine.set(WEB_SECTION, k.strip(), v.strip(), True)
    for ini in inis.values():
        ini.save()
    descriptor = json.loads(read_text(os.path.join(src, source_uproject))[0])
    descriptor['EngineAssociation'] = ''
    descriptor['Category'] = ''
    descriptor['Description'] = ''
    # FProjectDescriptor::Write leaves out an empty Modules list (the dialog saves the descriptor); UAT reads any "Modules"
    # key as a code project and then finds no targets for a Blueprint template such as TP_BlankBP
    if not descriptor.get('Modules'):
        descriptor.pop('Modules', None)
    if web_ready:
        plugins = descriptor.setdefault('Plugins', [])
        for plugin in WEB_DENY_PLUGINS:
            entry = next((p for p in plugins if p.get('Name') == plugin), None)
            if entry is None:
                entry = {'Name': plugin, 'Enabled': True}
                plugins.append(entry)
            deny = entry.setdefault('PlatformDenyList', [])
            if 'Wasm' not in deny:
                deny.append('Wasm')
    uproject = os.path.join(out, name + '.uproject')
    with open(uproject, 'w', encoding='utf-8', newline='\r\n') as f:
        json.dump(descriptor, f, indent='\t')
        f.write('\n')
    print(f'new_template_project: {uproject} from {template}: {copied} files; shared packs {", ".join(packs) or "none"}; '
          f'Substrate, Lumen and the new-project values set{f"; variant {variant}" if variant else ""}'
          f'{"; mobile deferred tier on" if mobile_deferred_tier else "; forward tier only"}'
          f'{"; desktop tier (experimental) on" if desktop_tier else ""}'
          f'{"; web-ready plugin rules" if web_ready else ""}')
    return uproject


def self_test():
    import tempfile
    tmp = tempfile.mkdtemp()
    try:
        p = os.path.join(tmp, 'Config', 'DefaultEngine.ini')
        os.makedirs(os.path.dirname(p))
        write_text(p, '[/Script/Engine.RendererSettings]\nr.Substrate=False\nr.ReflectionMethod=0\n\n[URL]\nGameName=X\n')
        ini = Ini(p)
        ini.set(R, 'r.Substrate', 'True', False)
        ini.set(R, 'r.ReflectionMethod', '1', True)
        ini.set(R, 'r.RayTracing', 'True', False)
        ini.set(WEB_SECTION, 'bTargetMobileDeferredTier', 'True')
        ini.set(WEB_SECTION, 'bTargetDesktopTier', 'True')
        ini.save()
        text = read_text(p)[0]
        assert 'r.Substrate=False' in text and 'r.ReflectionMethod=1' in text and 'r.RayTracing=True' in text, text
        assert text.index('r.RayTracing=True') < text.index('[URL]') and f'[{WEB_SECTION}]\r\nbTargetMobileDeferredTier=True\r\nbTargetDesktopTier=True' in text, text
        assert replace('GameName=TP_ThirdPersonBP', {'From': '%TEMPLATENAME%', 'To': '%PROJECTNAME%'}, 'TP_ThirdPersonBP', 'TPWeb') == 'GameName=TPWeb'
        rule = parse_struct_list('(Extensions=("cpp","h","ini","cs"),From="%TEMPLATENAME%",To="%PROJECTNAME%",bCaseSensitive=false)')
        assert rule['Extensions'] == ['cpp', 'h', 'ini', 'cs'] and not rule['bCaseSensitive']
        pack = parse_struct_list('(MountName="Characters",DetailLevels=("High"))')
        assert pack == {'MountName': 'Characters', 'DetailLevels': ['High'], 'bCaseSensitive': False}, pack
        try:
            list(walk(os.path.join(tmp, 'no-such-folder')))
            raise AssertionError('walk did not fail on an unreadable folder')
        except SystemExit:
            pass
        var = parse_variant('(Name="All",LocalizedDisplayNames=((Language="en",Text="All (a, b)")),SharedContentPacks=('
                            '(DetailLevels=(Standard),MountName="Variant_A"),(MountName="Input",DetailLevels=("High"))))')
        assert var['Name'] == 'All' and [p['MountName'] for p in var['SharedContentPacks']] == ['Variant_A', 'Input'], var
        assert var['SharedContentPacks'][1]['DetailLevels'] == ['High'], var
        print('new_template_project: self-test passed')
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--template')
    ap.add_argument('--out', help='the new project folder; its name is the project name')
    ap.add_argument('--engine-root', default=DEFAULT_ROOT, help='the folder holding Engine/ and Templates/')
    ap.add_argument('--detail', choices=['High', 'Standard'])
    ap.add_argument('--forward-only', action='store_true', help='leave out the mobile deferred tier')
    ap.add_argument('--desktop-tier', action='store_true', help='also cook the experimental desktop (SM5) tier')
    ap.add_argument('--variant', help="a TemplateDefs variant (the dialog's variant picker), e.g. Combat or All")
    ap.add_argument('--list-variants', action='store_true', help="print the template's variants and their packs")
    ap.add_argument('--web-setting', action='append', default=[])
    ap.add_argument('--web-ready', action='store_true')
    ap.add_argument('--force', action='store_true')
    ap.add_argument('--self-test', action='store_true')
    args = ap.parse_args(argv)
    if args.self_test:
        self_test()
        return 0
    if args.list_variants:
        if not args.template:
            ap.error('--list-variants needs --template')
        defs = template_defs(os.path.join(args.engine_root, 'Templates', args.template, 'Config', 'TemplateDefs.ini'))
        for v in defs['Variants']:
            print(f"{v['Name']}: {', '.join(p['MountName'] for p in v['SharedContentPacks'])}")
        return 0
    if not args.template or not args.out:
        ap.error('--template and --out are required')
    create(args.engine_root, args.template, os.path.abspath(args.out), args.detail, args.desktop_tier, args.web_setting,
           args.force, args.web_ready, args.variant, not args.forward_only)
    return 0


if __name__ == '__main__':
    sys.exit(main())
