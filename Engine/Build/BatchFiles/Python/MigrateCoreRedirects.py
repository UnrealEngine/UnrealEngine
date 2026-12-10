#!/usr/bin/env python3
# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
"""Moves [CoreRedirects] sections out of config files into the CoreRedirects config files the engine reads.

Self-contained: needs only the Python 3 standard library. The engine's own Python works:
Engine/Binaries/ThirdParty/Python3/<Platform>/python.

WHERE REDIRECTS LIVE NOW
    The engine and projects read their redirects from the CoreRedirects config hierarchy, and editor builds also read
    the CoreRedirectsEditor hierarchy. These are normal config files, one per layer, each with a [CoreRedirects]
    section: Engine/Config/BaseCoreRedirects.ini, <Project>/Config/DefaultCoreRedirects.ini, and the matching
    Restricted, platform and custom-config layers. A plugin reads one Config/CoreRedirects.ini, and in editor builds
    Config/CoreRedirectsEditor.ini, with no layers. [CoreRedirects] left in other config files still loads, but logs a
    one-time "has a deprecated [CoreRedirects] section" message.

WHAT THIS SCRIPT MOVES, EACH SOURCE INTO THE FILE OF ITS OWN LAYER
    Engine/Config/Base<Type>.ini                     -> Engine/Config/BaseCoreRedirects.ini
    Engine/Config/BaseEditor*.ini                    -> Engine/Config/BaseCoreRedirectsEditor.ini
    <Project>/Config/Default<Type>.ini               -> <Project>/Config/DefaultCoreRedirects.ini
    Config/<Platform>/<Platform><Type>.ini           -> Config/<Platform>/<Platform>CoreRedirects.ini
    Config/<Platform>/Base<Platform><Type>.ini       -> Config/<Platform>/Base<Platform>CoreRedirects.ini
    (and the same for Restricted layers, Platforms/<Platform>/Config/ and Config/Custom/<Name>/)
    <Plugin>/Config/<ini the plugin loads>.ini       -> <Plugin>/Config/CoreRedirects.ini
    <Plugin>/Config/<Editor ini the plugin loads>    -> <Plugin>/Config/CoreRedirectsEditor.ini

    - A plugin's ini moves only if the config system loads it for that plugin: its own Base<Plugin>.ini or
      Default<Plugin>.ini, an override of a known branch such as DefaultEngine.ini, or a plugin-prefixed override such
      as <Plugin>Game.ini. Moving any other file would make redirects live that are not registered today.
    - A plugin's file has no lower layer, so entries with "-", "!" or another command that edits a lower layer can't
      move into it. The script reports an ERROR for that plugin and leaves it alone.
    - Hotfix files, generated inis and files outside any config layer are left alone (SKIP).
    - Entries keep their order, commands and comments, and an entry that spans several lines moves as one. Each file
      keeps its line endings and byte order mark. Exact duplicates of an entry the destination already has are dropped.
    - An entry with no prefix gets "+". In a layered ini such an entry replaced the last entry added with the same key,
      so some of them may not be registered today. Each one is listed in a NOTE: adding "+" registers all of them.
    - An empty [CoreRedirects] section is removed (EMPTY).
    - Running it again changes nothing.

HOW TO RUN IT (STEPS FOR A PERSON OR AN AGENT)
    1. Preview: python -I MigrateCoreRedirects.py --dry-run <dirs or files>
       Pass the engine dir and each project dir, or the workspace root. Nothing is written.
    2. Read the report. Each line starts with a tag:
           MOVE   a source and its destination, with entry counts
           EMPTY  an empty section that will be removed
           NOTE   unprefixed entries that will get "+" (review them), or a file the move leaves empty
           SKIP   a file left alone, with the reason
           ERROR  a file that has to be migrated by hand; nothing is written for it
       The FILES block at the end lists every file to EDIT (check out), ADD (new) and DELETE (left empty).
    3. Check out every EDIT file, and any existing destination, so they are writable.
    4. Run it: python -I MigrateCoreRedirects.py <same paths>
    5. Add the ADD files to source control and delete the DELETE files.
    6. Confirm: python -I MigrateCoreRedirects.py --check <same paths> exits 0 and prints "Nothing to migrate."

HOW TO TEST THE RESULT
    - python -I MigrateCoreRedirects.py --self-test runs this script's own tests in a temporary directory.
    - Boot the editor (or any target) with "-LogCmds=LogCoreRedirects Verbose". The line
      "AddRedirect(CoreRedirects) adding N redirects" shows how many the engine and project hierarchy registered: N
      should equal the entries in the BaseCoreRedirects.ini and DefaultCoreRedirects.ini files read, plus any that
      were not registered before (NOTE lines). Each plugin file logs "AddRedirect(<path>) adding N redirects".
    - The log should have no "has a deprecated [CoreRedirects] section" line for a migrated file, and no new
      LogCoreRedirects warnings or errors.
    - A packaged game stages *CoreRedirects.ini and leaves out *CoreRedirectsEditor.ini.

Usage:
    python -I MigrateCoreRedirects.py [--dry-run | --check] <dirs or files> [...]
    python -I MigrateCoreRedirects.py --self-test
Exit code: 0 = done (or nothing to do), 1 = --check found work, an ERROR, or a failed test, 2 = usage error.
"""

import argparse
import os
import re
import sys

SECTION = "coreredirects"
EXCLUDED_DIRS = {"saved", "intermediate", "binaries", "deriveddatacache", ".git", "node_modules", "content"}
RESTRICTED_LAYERS = ("NotForLicensees", "NoRedist", "LimitedAccess")
# Branches a plugin's config dir can override
KNOWN_BRANCHES = {name.lower() for name in (
    "Engine", "Game", "Editor", "Input", "DeviceProfiles", "GameUserSettings", "Scalability", "RuntimeOptions",
    "InstallBundle", "Hardware", "GameplayTags", "Lightmass", "EditorPerProjectUserSettings", "EditorSettings",
    "EditorKeyBindings", "EditorLayout", "Crypto", "Encryption", "Compat", "PakFileRules")}
# The engine's known config files in the order it registers them (ENUMERATE_KNOWN_INI_FILES in ConfigCacheIni.h)
KNOWN_INI_ORDER = ("engine", "game", "input", "deviceprofiles", "gameusersettings", "scalability", "runtimeoptions",
                   "installbundle", "hardware", "gameplaytags")
# Commands that edit a lower layer, which a plugin's single file doesn't have
LAYER_COMMANDS = ("-", "!", "@", "*", "^")
ALREADY_MIGRATED = "already a CoreRedirects file"


class TextFile:
    """A text file's lines with their own line endings, and the encoding and BOM to write it back with."""

    def __init__(self, path):
        self.path = path
        with open(path, "rb") as f:
            raw = f.read()
        if raw.startswith(b"\xef\xbb\xbf"):
            self.bom, self.encoding = b"\xef\xbb\xbf", "utf-8"
        elif raw.startswith(b"\xff\xfe"):
            self.bom, self.encoding = b"\xff\xfe", "utf-16-le"
        elif raw.startswith(b"\xfe\xff"):
            self.bom, self.encoding = b"\xfe\xff", "utf-16-be"
        else:
            self.bom, self.encoding = b"", "utf-8"
        text = raw[len(self.bom):].decode(self.encoding)
        self.lines = text.splitlines(keepends=True)
        crlf = sum(1 for line in self.lines if line.endswith("\r\n"))
        self.eol = "\r\n" if crlf * 2 > len(self.lines) else "\n"

    def write(self):
        with open(self.path, "wb") as f:
            f.write(self.bom + "".join(self.lines).encode(self.encoding))


def display_path(path):
    """A path relative to the current directory, or the path itself when it is on another drive."""
    try:
        return os.path.relpath(path)
    except ValueError:
        return path


def strip_eol(line):
    return line.rstrip("\r\n")


def strip_trailing_comment(text):
    """Text before a // comment that is outside quotes, as the engine's parser drops it."""
    in_quotes = False
    for index, char in enumerate(text):
        if char == '"':
            in_quotes = not in_quotes
        elif not in_quotes and text.startswith("//", index):
            return text[:index]
    return text


def is_header(line):
    stripped = strip_trailing_comment(line).strip()
    return stripped.startswith("[") and stripped.endswith("]")


def header_name(line):
    return strip_trailing_comment(line).strip()[1:-1].strip().lower()


def is_blank(line):
    return not line.strip()


def is_comment(line):
    stripped = line.strip()
    return stripped.startswith(";") or stripped.startswith("#") or stripped.startswith("//")


def find_sections(lines):
    """Returns (header index, end index) for each [CoreRedirects] section; end is the next header or the end."""
    sections = []
    index = 0
    while index < len(lines):
        if is_header(lines[index]) and header_name(lines[index]) == SECTION:
            end = index + 1
            while end < len(lines) and not is_header(lines[end]):
                end += 1
            sections.append((index, end))
            index = end
        else:
            index += 1
    return sections


def continues(text, depth):
    """Whether an entry goes on to the next line, and the brace depth after this one. The engine joins lines inside
    {} brackets and lines that end with a backslash."""
    in_quotes = False
    for char in strip_trailing_comment(text):
        if char == '"':
            in_quotes = not in_quotes
        elif not in_quotes and char == "{":
            depth += 1
        elif not in_quotes and char == "}":
            depth = max(depth - 1, 0)
    return depth > 0 or text.rstrip().endswith("\\"), depth


def group_entries(lines):
    """Splits section lines into items: a blank or comment line on its own, or every physical line of one entry."""
    items = []
    index = 0
    while index < len(lines):
        line = lines[index]
        if is_blank(line) or is_comment(line):
            items.append([line])
            index += 1
            continue
        item = [line]
        more, depth = continues(strip_eol(line), 0)
        index += 1
        while more and index < len(lines):
            item.append(lines[index])
            more, depth = continues(strip_eol(lines[index]), depth)
            index += 1
        items.append(item)
    return items


def entry_body(text):
    """An entry without its packaging marker and command."""
    body = text.strip()
    if body.startswith("~"):
        body = body[1:]
    return body


def add_prefix(item):
    """Adds "+" to an entry with no command. Returns (the entry's lines without line endings, whether it was changed)."""
    texts = [strip_eol(line) for line in item]
    first = texts[0]
    indent = first[:len(first) - len(first.lstrip())]
    body = first.lstrip()
    marker = ""
    if body.startswith("~"):
        marker, body = "~", body[1:]
    if body.startswith(("+", ".") + LAYER_COMMANDS):
        return texts, False
    return [f"{indent}{marker}+{body}"] + texts[1:], True


def remove_unquoted_whitespace(text):
    out = []
    in_quotes = False
    for char in text:
        if char == '"':
            in_quotes = not in_quotes
        if in_quotes or not char.isspace():
            out.append(char)
    return "".join(out)


def entry_key(texts):
    """An entry as the engine sees it, for spotting one the destination already has. Whitespace inside quotes counts."""
    body = entry_body(" ".join(texts))
    command = ""
    if body.startswith(("+", ".") + LAYER_COMMANDS):
        command, body = body[0], body[1:]
    if command in ("+", "."):
        command = "+"
    key, _, value = body.partition("=")
    return command, key.strip().lower(), remove_unquoted_whitespace(value)


def split_section(lines, header, end):
    """Splits a section body into the lines that move and the lines that stay.

    A comment block at the end, set off from the last entry by a blank line and touching the next header, describes
    the next section and stays. Blank lines between the moved lines and what stays are left in place, so the
    surrounding sections keep one blank line between them.
    """
    body = lines[header + 1:end]
    keep_from = len(body)
    if end < len(lines):
        tail = keep_from
        while tail > 0 and is_comment(body[tail - 1]):
            tail -= 1
        if tail < keep_from and tail > 0 and is_blank(body[tail - 1]):
            keep_from = tail
    move_end = keep_from
    while move_end > 0 and is_blank(body[move_end - 1]):
        move_end -= 1
    moved = body[:move_end]
    while moved and is_blank(moved[0]):
        moved = moved[1:]
    stays = body[move_end:]
    # Removing the header after a blank line would leave two blank runs; keep the one before the header
    before_blank = header == 0 or is_blank(lines[header - 1])
    if before_blank:
        while stays and is_blank(stays[0]):
            stays = stays[1:]
    return moved, stays


def safe_listdir(path):
    try:
        return os.listdir(path)
    except OSError:
        return []


def find_plugin_root(config_dir):
    """The plugin dir that owns a config dir (<Plugin>/Config or one below it), or None."""
    current = config_dir
    for _ in range(3):
        parent = os.path.dirname(current)
        if os.path.basename(current).lower() == "config":
            return parent if any(name.lower().endswith(".uplugin") for name in safe_listdir(parent)) else None
        if parent == current:
            return None
        current = parent
    return None


def find_plugin_name(plugin_root):
    """The plugin's name from its .uplugin, or None if the dir has none."""
    for name in sorted(safe_listdir(plugin_root)):
        if name.lower().endswith(".uplugin"):
            return name[:-len(".uplugin")]
    return None


def plugin_branch(ini_name, plugin_name):
    """The branch a plugin ini adds to, or None if the config system doesn't load it for the plugin."""
    stem = ini_name[:-len(".ini")]
    for prefix in ("Default", "Base"):
        if stem.lower().startswith(prefix.lower()):
            stem = stem[len(prefix):]
            break
    if stem.lower() == plugin_name.lower():
        return plugin_name
    if stem.lower() in KNOWN_BRANCHES:
        return stem
    if stem.lower().startswith(plugin_name.lower()) and stem[len(plugin_name):].lower() in KNOWN_BRANCHES:
        return stem[len(plugin_name):]
    return None


def classify_plugin(path, config_dir):
    """Returns (destination, None) for a plugin ini to migrate, or (None, reason) for one left alone."""
    if os.path.basename(config_dir).lower() != "config":
        return None, "plugin ini in a subfolder of Config (platform or other)"
    plugin_name = find_plugin_name(os.path.dirname(config_dir))
    if plugin_name is None:
        return None, "no .uplugin next to this Config dir, so nothing loads it"
    branch = plugin_branch(os.path.basename(path), plugin_name)
    if branch is None:
        return None, f"not loaded for plugin {plugin_name}; moving it would register redirects that aren't live today"
    # The plugin's own branch is read in every build; only the Editor branches are editor-only
    is_editor = branch.lower() != plugin_name.lower() and branch.lower().startswith("editor")
    return os.path.join(config_dir, "CoreRedirectsEditor.ini" if is_editor else "CoreRedirects.ini"), None


def is_engine_dir(path):
    return os.path.isfile(os.path.join(path, "Build", "Build.version")) and os.path.isfile(
        os.path.join(path, "Config", "BaseEngine.ini"))


def root_kind(root):
    """'engine' or 'project' for a directory whose Config the engine reads, else None."""
    if is_engine_dir(root):
        return "engine"
    if any(name.lower().endswith(".uproject") for name in safe_listdir(root)):
        return "project"
    parent = os.path.dirname(root)
    if os.path.basename(parent).lower() == "programs":
        return "project"
    # A Restricted layer of the engine (Engine/Restricted/<Layer>) or of a project (<Project>/Restricted/<Layer>, or
    # Engine/Restricted/<Layer>/<project path under the engine>)
    current = root
    while True:
        parent = os.path.dirname(current)
        if parent == current:
            return None
        if os.path.basename(parent).lower() == "restricted" and os.path.basename(current) in RESTRICTED_LAYERS:
            owner = os.path.dirname(parent)
            relative = os.path.relpath(root, current)
            if relative == ".":
                return root_kind(owner)
            return root_kind(os.path.join(owner, relative))
        current = parent


def find_layer(config_dir):
    """(root dir, platform name or None) for a dir that holds config layer files, or (None, None)."""
    name = os.path.basename(config_dir)
    parent = os.path.dirname(config_dir)
    if name.lower() == "config":
        # Platforms/<Platform>/Config is the platform extension form of Config/<Platform>
        if os.path.basename(os.path.dirname(parent)).lower() == "platforms":
            return os.path.dirname(os.path.dirname(parent)), os.path.basename(parent)
        return parent, None
    if os.path.basename(parent).lower() == "config":
        return os.path.dirname(parent), name
    # Config/Custom/<Name> and Config/<Platform>/Custom/<Name>
    if os.path.basename(parent).lower() == "custom":
        found_root, platform = find_layer(os.path.dirname(parent))
        return found_root, platform
    return None, None


def classify(path):
    """Returns (destination, None) for a file to migrate, or (None, reason) for one left alone."""
    path = os.path.abspath(path)
    name = os.path.basename(path)
    config_dir = os.path.dirname(path)
    parts = [p.lower() for p in path.split(os.sep)]
    if not name.lower().endswith(".ini"):
        return None, "not an .ini file"
    if name.lower().endswith(("coreredirects.ini", "coreredirectseditor.ini")):
        return None, ALREADY_MIGRATED
    if "hotfix" in parts:
        return None, "hotfix file, pushed at runtime"
    if find_plugin_root(config_dir) is not None or "plugins" in parts:
        return classify_plugin(path, config_dir)

    root, platform = find_layer(config_dir)
    if root is None or root_kind(root) is None:
        return None, "not in a config layer (no engine, project, program or Restricted layer here)"
    stem = name[:-len(".ini")]
    prefix = ""
    for layer in ("Base", "Default"):
        if stem.lower().startswith(layer.lower()):
            prefix = stem[:len(layer)]
            break
    if platform is not None:
        if not stem[len(prefix):].lower().startswith(platform.lower()):
            return None, f"not named after its platform layer ({platform})"
        prefix = stem[:len(prefix) + len(platform)]
    elif not prefix:
        return None, "not a Base*.ini or Default*.ini"
    ini_type = stem[len(prefix):]
    if not ini_type or ini_type.lower().startswith("generated"):
        return None, "generated or unnamed ini"
    suffix = "CoreRedirectsEditor.ini" if ini_type.lower().startswith("editor") else "CoreRedirects.ini"
    return os.path.join(config_dir, prefix + suffix), None


def find_candidates(top, report):
    """Every ini under top with a [CoreRedirects] section, skipping build output and content."""
    found = []
    for dirpath, dirnames, filenames in os.walk(top):
        dirnames[:] = sorted(d for d in dirnames if d.lower() not in EXCLUDED_DIRS)
        for filename in sorted(filenames):
            if not filename.lower().endswith(".ini"):
                continue
            path = os.path.join(dirpath, filename)
            try:
                text = TextFile(path)
            except (OSError, UnicodeDecodeError) as error:
                report.append(f"ERROR {display_path(path)}: could not be read, so it was not checked: {error}")
                continue
            if find_sections(text.lines):
                found.append(path)
    return found


def source_order(path):
    """Sources in the order the engine registers their branches: its known config files (ENUMERATE_KNOWN_INI_FILES in
    ConfigCacheIni.h) in that order, then the rest by name."""
    stem = os.path.basename(path).lower()
    # The longest match, so DefaultGameUserSettings.ini counts as GameUserSettings and not Game
    matches = [branch for branch in KNOWN_INI_ORDER if stem.endswith(branch + ".ini")]
    rank = KNOWN_INI_ORDER.index(max(matches, key=len)) if matches else len(KNOWN_INI_ORDER)
    return (rank, stem, path)


def migrate(destination, sources, dry_run, report, changes):
    """Moves the [CoreRedirects] sections of sources into destination, and records each file it changes in changes
    ("edit", "add" and "delete" sets). Returns False on an error."""
    is_plugin_destination = os.path.basename(destination).lower() in ("coreredirects.ini", "coreredirectseditor.ini")
    texts = [TextFile(path) for path in sources]
    plans = []
    for text in texts:
        sections = find_sections(text.lines)
        items = []
        for header, end in sections:
            moved, _ = split_section(text.lines, header, end)
            items.extend(group_entries(moved))
        if is_plugin_destination:
            bad = [strip_eol(item[0]).strip() for item in items
                   if not is_blank(item[0]) and not is_comment(item[0]) and entry_body(item[0]).startswith(LAYER_COMMANDS)]
            if bad:
                report.append(f"ERROR {text.path}: [CoreRedirects] uses commands a plugin's single file can't express, "
                              f"migrate by hand: {bad[:3]}")
                return False
        plans.append((text, sections, items))
    if not any(sections for _, sections, _ in plans):
        return True

    destination_exists = os.path.exists(destination)
    if destination_exists:
        dest = TextFile(destination)
        dest_sections = find_sections(dest.lines)
        if not dest_sections:
            report.append(f"ERROR {destination}: exists but has no [CoreRedirects] section")
            return False
    else:
        first = texts[0]
        dest = TextFile.__new__(TextFile)
        dest.path, dest.bom, dest.encoding, dest.eol = destination, first.bom, first.encoding, first.eol
        dest.lines = [f"[CoreRedirects]{first.eol}"]
        dest_sections = [(0, 1)]

    existing = set()
    for header, end in dest_sections:
        for item in group_entries(dest.lines[header + 1:end]):
            if not is_blank(item[0]) and not is_comment(item[0]):
                existing.add(entry_key([strip_eol(line) for line in item]))

    added_lines = []
    for text, sections, items in plans:
        entries = prefixed = comments = skipped = 0
        block = []
        unprefixed = []
        for item in items:
            if is_blank(item[0]) or is_comment(item[0]):
                comments += 0 if is_blank(item[0]) else 1
                block.append(strip_eol(item[0]))
                continue
            texts_out, was_prefixed = add_prefix(item)
            key = entry_key(texts_out)
            if key in existing:
                skipped += 1
                continue
            existing.add(key)
            entries += 1
            if was_prefixed:
                prefixed += 1
                unprefixed.append(strip_eol(item[0]).strip())
            block.extend(texts_out)
        if entries == 0 and skipped == 0:
            # A section with no entries is removed, so no destination is created just to hold its comments
            report.append(f"EMPTY {display_path(text.path)}: [CoreRedirects] has no entries, removed "
                          f"({comments} comments dropped)")
        else:
            if block:
                if added_lines or len(dest.lines) > 1 or destination_exists:
                    added_lines.append("")
                added_lines.extend(block)
            report.append(f"MOVE  {display_path(text.path)} -> {display_path(destination)}: {entries} entries, "
                          f"{comments} comments, {prefixed} given '+', {skipped} already there")
            if unprefixed:
                report.append(f"NOTE  {display_path(text.path)}: {len(unprefixed)} entries had no prefix. In a "
                              "layered ini each replaced the last entry added with the same key, so some may not be "
                              "registered today. Review them:")
                report.extend(f"        {entry}" for entry in unprefixed)

        # Remove the sections from the source, last first so the indices hold
        for header, end in reversed(sections):
            _, stays = split_section(text.lines, header, end)
            start = header
            if end == len(text.lines) and not stays:
                # A section at the end of the file takes the blank lines before it along, so the file ends as it did
                while start > 0 and is_blank(text.lines[start - 1]):
                    start -= 1
            text.lines[start:end] = stays
        if not sections:
            continue
        if any(not is_blank(line) for line in text.lines):
            changes["edit"].add(text.path)
        else:
            report.append(f"NOTE  {display_path(text.path)}: nothing is left in this file; delete it")
            changes["delete"].add(text.path)

    if added_lines:
        # Append to the end of the destination's last [CoreRedirects] section, before any trailing blank lines
        _, end = dest_sections[-1]
        insert_at = end
        while insert_at > dest_sections[-1][0] + 1 and is_blank(dest.lines[insert_at - 1]):
            insert_at -= 1
        if insert_at > 0 and not dest.lines[insert_at - 1].endswith(("\n", "\r")):
            dest.lines[insert_at - 1] += dest.eol
        # A new file starts with the header and its first block, without a blank line between them
        if len(dest.lines) == 1 and not destination_exists and added_lines and added_lines[0] == "":
            added_lines = added_lines[1:]
        dest.lines[insert_at:insert_at] = [line + dest.eol for line in added_lines]
        changes["edit" if destination_exists else "add"].add(destination)

    if not dry_run:
        # The destination first: if it can't be written, the sources still hold their redirects
        if added_lines:
            dest.write()
        for text, sections, _ in plans:
            if sections:
                text.write()
    return True


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("paths", nargs="*", help="Workspace directories to search, or individual ini files")
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--dry-run", action="store_true", help="Report what would move without writing anything")
    modes.add_argument("--check", action="store_true", help="Like --dry-run, and exit 1 if anything would change")
    modes.add_argument("--self-test", action="store_true", help="Run this script's own tests and exit")
    args = parser.parse_args(argv)
    if args.self_test:
        return run_self_tests()
    if not args.paths:
        parser.error("give at least one directory or ini file")
    dry_run = args.dry_run or args.check

    by_destination = {}
    report = []
    changes = {"edit": set(), "add": set(), "delete": set()}
    for path in args.paths:
        if os.path.isdir(path):
            candidates = find_candidates(path, report)
        elif os.path.isfile(path):
            candidates = [path]
        else:
            print(f"error: {path} does not exist", file=sys.stderr)
            return 2
        for candidate in candidates:
            destination, reason = classify(candidate)
            if destination is None:
                if reason != ALREADY_MIGRATED:
                    report.append(f"SKIP  {display_path(candidate)}: {reason}")
                continue
            by_destination.setdefault(destination, set()).add(os.path.abspath(candidate))

    ok = not any(line.startswith("ERROR") for line in report)
    for destination in sorted(by_destination):
        try:
            ok &= migrate(destination, sorted(by_destination[destination], key=source_order), dry_run, report, changes)
        except OSError as error:
            report.append(f"ERROR {display_path(destination)}: {error}")
            ok = False

    for line in report:
        print(line)
    changed = any(changes.values())
    if changed:
        print("FILES " + ("that would change (check out EDIT files before running for real)" if dry_run else "changed"))
        for kind in ("edit", "add", "delete"):
            for path in sorted(changes[kind]):
                print(f"{kind.upper():6} {display_path(path)}")
    else:
        print("Nothing to migrate.")
    if not ok:
        return 1
    return 1 if args.check and changed else 0


# ---------------------------------------------------------------------------------------------------------------------
# Self-tests: python -I MigrateCoreRedirects.py --self-test

def run_self_tests():
    """Runs the tests below in a temporary directory. Returns 0 if they all pass, else 1."""
    import contextlib
    import io
    import shutil
    import tempfile
    import unittest

    class MigrateTests(unittest.TestCase):
        def setUp(self):
            self.root = tempfile.mkdtemp(prefix="MigrateCoreRedirects-")
            self.write("Engine/Build/Build.version", "{}\n")
            self.write("Engine/Config/BaseEngine.ini", "[Core.System]\nPaths=x\n")
            self.write("Proj/Proj.uproject", "{}\n")
            self.write("Proj/Plugins/P/P.uplugin", "{}\n")

        def tearDown(self):
            shutil.rmtree(self.root, ignore_errors=True)

        def path(self, relative):
            return os.path.join(self.root, *relative.split("/"))

        def write(self, relative, text, raw=None):
            full = self.path(relative)
            os.makedirs(os.path.dirname(full), exist_ok=True)
            with open(full, "wb") as f:
                f.write(raw if raw is not None else text.encode("utf-8"))

        def read(self, relative):
            with open(self.path(relative), "rb") as f:
                return f.read().decode("utf-8")

        def run_script(self, *args):
            output = io.StringIO()
            with contextlib.redirect_stdout(output):
                code = main([*args, self.root])
            return code, output.getvalue()

        def test_engine_and_project_layers(self):
            self.write("Engine/Config/BaseEngine.ini",
                       "[Core.System]\nPaths=x\n\n[CoreRedirects]\n; doc\n+ClassRedirects=(OldName=\"A\",NewName=\"B\")\n"
                       "\n[SystemSettings] // trailing comment\nr.Foo=1\n")
            self.write("Engine/Config/BaseEditor.ini", "[CoreRedirects]\n+ClassRedirects=(OldName=\"Ed\",NewName=\"EdNew\")\n")
            self.write("Proj/Config/DefaultGame.ini", "[CoreRedirects]\n+ClassRedirects=(OldName=\"G\",NewName=\"GNew\")\n")
            code, out = self.run_script()
            self.assertEqual(code, 0, out)
            self.assertEqual(self.read("Engine/Config/BaseCoreRedirects.ini"),
                             "[CoreRedirects]\n; doc\n+ClassRedirects=(OldName=\"A\",NewName=\"B\")\n")
            self.assertEqual(self.read("Engine/Config/BaseEngine.ini"),
                             "[Core.System]\nPaths=x\n\n[SystemSettings] // trailing comment\nr.Foo=1\n")
            self.assertIn("EdNew", self.read("Engine/Config/BaseCoreRedirectsEditor.ini"))
            self.assertIn("GNew", self.read("Proj/Config/DefaultCoreRedirects.ini"))
            self.assertIn("DELETE", out)
            self.assertEqual(self.run_script("--check")[0], 0)

        def test_platform_layer_keeps_commands_eol_and_bom(self):
            self.write("Engine/Config/Windows/BaseWindowsEngine.ini", None,
                       raw=b"\xef\xbb\xbf[CoreRedirects]\r\n-ClassRedirects=(OldName=\"A\",NewName=\"B\")\r\n\r\n[Other]\r\nk=v\r\n")
            code, out = self.run_script()
            self.assertEqual(code, 0, out)
            with open(self.path("Engine/Config/Windows/BaseWindowsCoreRedirects.ini"), "rb") as f:
                self.assertEqual(f.read(), b"\xef\xbb\xbf[CoreRedirects]\r\n-ClassRedirects=(OldName=\"A\",NewName=\"B\")\r\n")

        def test_whitespace_inside_quotes_is_significant(self):
            self.write("Proj/Config/DefaultEngine.ini",
                       "[CoreRedirects]\n+ClassRedirects=(OldName=\"A B\",NewName=\"X\")\n"
                       "+ClassRedirects=(OldName=\"AB\",NewName=\"X\")\n+ClassRedirects=(OldName=\"AB\", NewName=\"X\")\n")
            self.run_script()
            text = self.read("Proj/Config/DefaultCoreRedirects.ini")
            self.assertIn("\"A B\"", text)
            self.assertEqual(text.count("OldName=\"AB\""), 1)

        def test_unprefixed_entries_get_plus_and_a_note(self):
            self.write("Proj/Config/DefaultEngine.ini",
                       "[CoreRedirects]\nPropertyRedirects=(OldName=\"C.A\",NewName=\"C.B\")\n"
                       "StructRedirects=(OldName=\"S\",NewName=\"T\",ValueChanges={\n  (\"a\",\"b\")\n})\n")
            code, out = self.run_script()
            text = self.read("Proj/Config/DefaultCoreRedirects.ini")
            self.assertIn("+PropertyRedirects=", text)
            self.assertIn("+StructRedirects=", text)
            self.assertIn("\n  (\"a\",\"b\")\n})\n", text)
            self.assertIn("2 entries had no prefix", out)

        def test_branch_order(self):
            for name in ("DeviceProfiles", "Input", "Game"):
                self.write(f"Proj/Config/Default{name}.ini", f"[CoreRedirects]\n+ClassRedirects=(OldName=\"{name}\",NewName=\"N\")\n")
            self.run_script()
            text = self.read("Proj/Config/DefaultCoreRedirects.ini")
            self.assertLess(text.index("\"Game\""), text.index("\"Input\""))
            self.assertLess(text.index("\"Input\""), text.index("\"DeviceProfiles\""))

        def test_empty_section_counts_for_check(self):
            self.write("Proj/Config/DefaultInput.ini", "[CoreRedirects]\n; nothing\n\n[Input]\na=b\n")
            code, out = self.run_script("--check")
            self.assertEqual(code, 1, out)
            self.assertIn("EMPTY", out)
            self.run_script()
            self.assertEqual(self.read("Proj/Config/DefaultInput.ini"), "[Input]\na=b\n")
            self.assertFalse(os.path.exists(self.path("Proj/Config/DefaultCoreRedirects.ini")))

        def test_plugin_rules(self):
            self.write("Proj/Plugins/P/Config/DefaultP.ini", "[CoreRedirects]\n+PackageRedirects=(OldName=\"/P/A\",NewName=\"/P/B\")\n")
            self.write("Proj/Plugins/P/Config/DefaultUnrelated.ini", "[CoreRedirects]\n+PackageRedirects=(OldName=\"/P/C\",NewName=\"/P/D\")\n")
            code, out = self.run_script()
            self.assertIn("/P/B", self.read("Proj/Plugins/P/Config/CoreRedirects.ini"))
            self.assertIn("not loaded for plugin P", out)
            self.assertIn("/P/C", self.read("Proj/Plugins/P/Config/DefaultUnrelated.ini"))

        def test_plugin_refuses_layer_commands(self):
            self.write("Proj/Plugins/P/Config/DefaultP.ini", "[CoreRedirects]\n-PackageRedirects=(OldName=\"/P/A\",NewName=\"/P/B\")\n")
            code, out = self.run_script()
            self.assertEqual(code, 1)
            self.assertIn("ERROR", out)
            self.assertFalse(os.path.exists(self.path("Proj/Plugins/P/Config/CoreRedirects.ini")))

        def test_plugin_dir_as_search_root(self):
            self.write("Proj/Plugins/P/Config/DefaultP.ini", "[CoreRedirects]\n+PackageRedirects=(OldName=\"/P/A\",NewName=\"/P/B\")\n")
            output = io.StringIO()
            with contextlib.redirect_stdout(output):
                main([self.path("Proj/Plugins/P")])
            self.assertTrue(os.path.exists(self.path("Proj/Plugins/P/Config/CoreRedirects.ini")), output.getvalue())

        def test_left_alone(self):
            self.write("Proj/Hotfix/X/Chaos_DefaultEngine.ini", "[CoreRedirects]\n+ClassRedirects=(OldName=\"H\",NewName=\"N\")\n")
            self.write("Proj/Config/BaseEngine.txt", "[CoreRedirects]\n+ClassRedirects=(OldName=\"T\",NewName=\"N\")\n")
            code, out = self.run_script()
            self.assertIn("hotfix", out)
            self.assertIn("[CoreRedirects]", self.read("Proj/Hotfix/X/Chaos_DefaultEngine.ini"))
            output = io.StringIO()
            with contextlib.redirect_stdout(output):
                main([self.path("Proj/Config/BaseEngine.txt")])
            self.assertIn("not an .ini file", output.getvalue())

        def test_second_run_changes_nothing(self):
            self.write("Proj/Config/DefaultEngine.ini", "[CoreRedirects]\n+ClassRedirects=(OldName=\"A\",NewName=\"B\")\n\n[X]\nk=v\n")
            self.run_script()
            code, out = self.run_script("--check")
            self.assertEqual(code, 0, out)
            self.assertIn("Nothing to migrate.", out)

    suite = unittest.defaultTestLoader.loadTestsFromTestCase(MigrateTests)
    result = unittest.TextTestRunner(verbosity=2).run(suite)
    return 0 if result.wasSuccessful() else 1


if __name__ == "__main__":
    sys.exit(main())
