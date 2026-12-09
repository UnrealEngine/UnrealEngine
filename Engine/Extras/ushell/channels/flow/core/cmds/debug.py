# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import os
import re
import sys
import pprint
import hashlib
import marshal
import flow.cmd
import flow.describe
from pathlib import Path
from flow.text import text
from urllib.request import urlopen, Request, URLError

#-------------------------------------------------------------------------------
def _get_ssl_context():
    # Try and get the certifi CA file
    try:
        import certifi
        cafile_path = certifi.where()

        import ssl
        ssl_context = ssl.SSLContext()
        ssl_context.load_verify_locations(cafile=cafile_path)
    except ImportError:
        ssl_context = None

    return ssl_context

#-------------------------------------------------------------------------------
def _http_get(url, on_data):
    ssl_context = _get_ssl_context()

    # Fire up an http client to get the url.
    client = urlopen(url, context=ssl_context)
    if (client.status // 100) != 2:
        assert False, f"Error creating HTTP client for {url}"

    # Get the download's file name
    content_header = client.headers.get("content-disposition", "")
    m = re.search(r'filename="?([^;"]+)"?(;|$)', content_header)
    if m: file_name = m.group(1)
    else: file_name = os.path.basename(client.url)

    # Do the download.
    recv_size = 0
    total_size = int(client.headers.get("content-length"))
    while chunk := client.read(128 << 10):
        recv_size += len(chunk)
        on_data(file_name, recv_size, total_size, chunk)

#-------------------------------------------------------------------------------
def _github_get_json(url):
    import json

    headers = {
        "Accept"        : "application/vnd.github+json",
        "User-Agent"    : "ushell",
    }

    # An access token isn't required but it does lift the API's rate limit from
    # a rather meagre 60-requests-per-hour up to something more usable.
    token = os.getenv("GITHUB_TOKEN") or os.getenv("GH_TOKEN")
    if token:
        headers["Authorization"] = "Bearer " + token

    request = Request(url, headers=headers)
    with urlopen(request, context=_get_ssl_context()) as client:
        return json.load(client)

#-------------------------------------------------------------------------------
def _github_repo_from_url(url):
    m = re.match(r"https?://(?:www\.)?github\.com/([^/]+)/([^/#?]+)", url or "")
    if not m:
        return None

    owner, repo = m.group(1), m.group(2)
    if repo.endswith(".git"):
        repo = repo[:-4]

    return f"{owner}/{repo}"

#-------------------------------------------------------------------------------
def _tool_github_repo(tool):
    # A tool's payload URLs can be relative to an optional base URL, so both are
    # candidates for spotting that a tool is sourced from GitHub.
    base_url = tool._url or ""
    if repo := _github_repo_from_url(base_url):
        return repo

    for bundle in tool._bundles.values():
        for url, _ in bundle._payloads:
            if repo := _github_repo_from_url(base_url + url):
                return repo

    return None

#-------------------------------------------------------------------------------
def _version_key(version):
    version = version.strip().lstrip("vV")
    return tuple(int(x) for x in re.findall(r"\d+", version))



#-------------------------------------------------------------------------------
class Debug(flow.cmd.Cmd):
    """ Shows debug information about the internal state of the session """

    def main(self):
        channel = self.get_channel()
        system = channel.get_system()

        with open(system.get_working_dir() + "manifest", "rb") as x:
            manifest = marshal.load(x)

        cmd_tree = manifest["cmd_tree"]
        pprint.pprint(manifest)

        print()
        session = self.get_noticeboard(self.Noticeboard.SESSION)
        session.debug(pprint.pprint)

#-------------------------------------------------------------------------------
class Invalidate(flow.cmd.Cmd):
    """ Invalidates cached state such that initialisation runs again the next
    time the shell is started up."""

    def main(self):
        from pathlib import Path

        channel = self.get_channel()
        system = channel.get_system()
        working_dir = Path(system.get_working_dir())
        print(working_dir)

        for manifest_path in working_dir.glob("**/manifest"):
            if not manifest_path.parent.samefile(working_dir):
                print("Removing:", manifest_path.relative_to(working_dir))
                manifest_path.unlink(missing_ok=True)

        (working_dir / "manifest").unlink(missing_ok=True)

#-------------------------------------------------------------------------------
class Wipe(flow.cmd.Cmd):
    """ Wipes everything. """

    def main(self):
        import shutil
        from pathlib import Path

        channel = self.get_channel()
        system = channel.get_system()
        for item in (system.get_temp_dir(), system.get_working_dir()):
            print("Removing:", item, end="")
            shutil.rmtree(item, ignore_errors=True)
            print("")

        del_dir = Path(system.get_working_dir()) / f"$cleaner/{os.getpid()}"
        del_dir.mkdir(parents=True, exist_ok=True)

        tool_dir = Path(system.get_tools_dir())
        print("Tools dir:", tool_dir)
        for i, item in enumerate(tool_dir.glob("*")):
            if not item.is_dir():
                continue

            print("Removing tool:", item.name, end="")
            item = item.rename(del_dir / str(i))
            shutil.rmtree(item, ignore_errors=True)
            print("...pending" if item.is_dir() else "")

#-------------------------------------------------------------------------------
class Paths(flow.cmd.Cmd):
    """ Prints behind-the-scenes paths. """

    def gather(self):
        for item in Path(__file__).parents:
            if (item / "ushell.bat").is_file():
                deploy_dir = item
                break
        else:
            deploy_path = "?unknown?"

        channel = self.get_channel()
        system = channel.get_system()
        condition = lambda x: Path(x).resolve()
        return {
            "deploy"    : condition(deploy_dir),
            "working"   : condition(system.get_working_dir()),
            "shims"     : condition(system.get_working_dir()) / "shims",
            "tools"     : condition(system.get_tools_dir()),
            "temp"      : condition(system.get_temp_dir()),
        }

    def main(self):
        for name, dir in self.gather().items():
            print("%-8s:" % name, dir)

#-------------------------------------------------------------------------------
class Browse(Paths):
    """ Opens internal support directories in a file browser. """
    what = flow.cmd.Arg(str, "Supporting component's path to explore")
    complete_what = ("deploy", "working", "tools", "temp", "shims")

    def main(self):
        paths = self.gather()
        what = self.args.what.lower()
        if what not in paths:
            self.print_error(f"Not sure how to browse '{what}'")
            return False

        dest = paths[what]
        print(what, "=", dest)

        if os.name != "nt":
            self.print_warning("...fancy a shot at an implementation for this platform?")
            return False

        explorer_arg = ("explorer.exe", "/e,/expand,", dest)
        print("Launching:", *explorer_arg)
        import subprocess as sp
        sp.run(explorer_arg)

#-------------------------------------------------------------------------------
class _Channels(flow.cmd.Cmd):
    def main(self):
        channel = self.get_channel()
        system = channel.get_system()

        with open(system.get_working_dir() + "manifest", "rb") as x:
            manifest = marshal.load(x)

        self.channels = {}
        for item in (x for x in manifest["channels"] if x["tools"]):
            self.channels[item["name"]] = {
                "tools" : item["tools"],
                "path" : item["path"],
            }

#-------------------------------------------------------------------------------
class Tools(_Channels):
    """ Prints debug information about tools. """

    def main(self):
        super().main()
        pprint.pprint(self.channels)

#-------------------------------------------------------------------------------
class _ToolVisitor(_Channels):
    def visit_tools(self, name, manifest):
        def import_script(script_path):
            import importlib.util as import_util
            spec = import_util.spec_from_file_location("", script_path)
            module = import_util.module_from_spec(spec)
            spec.loader.exec_module(module)
            return module

        tools = {}
        module = import_script(Path(manifest["path"]) / "describe.flow.py")
        for item_name in dir(module):
            item = getattr(module, item_name)
            if isinstance(item, flow.describe.Tool):
                tools[item_name] = item

        if tools and hasattr(self, "visit_channel"):
            self.visit_channel(name)

        for tool_name, tool in tools.items():
            self.visit_tool(tool_name, tool)

    def main(self):
        super().main()
        for name, manifest in self.channels.items():
            self.visit_tools(name, manifest)

#-------------------------------------------------------------------------------
class Sha1s(_ToolVisitor):
    """ Shows channels' tools SHA1s """

    def visit_channel(self, name):
        print("--", name)

    def visit_tool(self, name, tool):
        def on_data(file_name, recv_size, total_size, data):
            if sys.stdout.isatty():
                print("%.02f%%" % ((recv_size * 100) / total_size), end="\r")
            digest.update(data)

        base_url = tool._url or ""
        for bundle_name, bundle in tool._bundles.items():
            digest = hashlib.sha1()
            for url, file_type in bundle._payloads:
                url = (base_url + url).replace("$VERSION", tool._version)
                try: _http_get(url, on_data)
                except URLError: pass
            sha1 = digest.hexdigest()

            print(rf'{name}{bundle_name}.sha1("{sha1}")')

#-------------------------------------------------------------------------------
class ToolUpdates(_ToolVisitor):
    """ Checks GitHub-hosted tools to see if there is a newer release than the
    version the channels are currently pinned to. """

    def main(self):
        self._seen = {}
        self._errors = {}
        self._updates = 0
        super().main()

        if not self._updates:
            self.print_info("All GitHub-hosted tools are up to date")

    def visit_channel(self, name):
        print("--", name)

    def visit_tool(self, name, tool):
        repo = _tool_github_repo(tool)
        if not repo:
            return

        current = tool._version or ""
        print("  %-24s %-12s" % (name, current), end="")

        latest = self._get_latest_release(repo)
        if latest is None:
            print(text.grey(f"? {self._errors[repo]} ({repo})"))
            return

        try: outdated = _version_key(latest) > _version_key(current)
        except ValueError: outdated = latest.lstrip("vV") != current.lstrip("vV")

        if outdated:
            self._updates += 1
            print(text.light_yellow(f"-> {latest}"), text.grey(f"({repo})"))
        else:
            print(text.green("up to date"), text.grey(f"({repo})"))

    def _get_latest_release(self, repo):
        # The same tool can be described by more than one channel so results are
        # cached to keep the number of API requests down.
        if repo in self._seen:
            return self._seen[repo]

        url = f"https://api.github.com/repos/{repo}/releases/latest"
        try:
            latest = _github_get_json(url).get("tag_name") or ""
            if not latest:
                self._errors[repo] = "no tag_name in latest release"
                latest = None
        except URLError as e:
            reason = getattr(e, "reason", e)
            if getattr(e, "code", None) == 404:
                reason = "no releases published"
            elif getattr(e, "code", None) in (403, 429):
                reason = "rate limited (set GITHUB_TOKEN)"
            self._errors[repo] = str(reason)
            latest = None

        self._seen[repo] = latest
        return latest

#-------------------------------------------------------------------------------
class Arguments(flow.cmd.Cmd):
    """ Prints the given arguments as they would be received by commands """
    arguments = flow.cmd.Arg([str], "Arguments to print")

    def main(self):
        for i, arg in enumerate(self.args.arguments):
            print("%-2d:" % i, arg)
