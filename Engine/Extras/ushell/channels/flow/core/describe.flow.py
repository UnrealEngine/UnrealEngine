# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import os
import flow.describe

#-------------------------------------------------------------------------------
fd = flow.describe.Tool()
fd.version("10.5.0")
fd.url("https://github.com/sharkdp/fd/releases/download/v$VERSION/fd-v$VERSION-")
fd.bundle(platform="win32",        payload="x86_64-pc-windows-msvc.zip",     bin="fd.exe", sha1="353d32bb334089efdac0a121353ac9386039dfb4")
fd.bundle(platform="linux",        payload="x86_64-unknown-linux-musl.tar.gz", bin="fd",   sha1="eff80d26a18bc9a40435dc28cf046fc82e36a2dd")
fd.bundle(platform="darwin-arm64", payload="aarch64-apple-darwin.tar.gz",    bin="fd",     sha1="da569d633ac5befd0ec4cf2ae3598c22b457c746")

#-------------------------------------------------------------------------------
fzf = flow.describe.Tool()
fzf.version("0.74.3")
fzf.url("https://github.com/junegunn/fzf/releases/download/v$VERSION/fzf-$VERSION-")
fzf.bundle(platform="win32",        payload="windows_amd64.zip",   bin="fzf.exe", sha1="6efe103fdc52724cdc5849d3ac20c975ad14ee75")
fzf.bundle(platform="linux",        payload="linux_amd64.tar.gz",  bin="fzf",     sha1="3808e3b47dfa986954ae007d345c96e5e302e45e")
fzf.bundle(platform="darwin-arm64", payload="darwin_arm64.tar.gz", bin="fzf",     sha1="16a05afd2d0407fca03adf4d9cdae3ce8208872d")



#-------------------------------------------------------------------------------
help_cmd = flow.describe.Command()
help_cmd.source("cmds/help.py", "Help")
help_cmd.invoke("help")

help_readme = flow.describe.Command()
help_readme.source("cmds/help.py", "ReadMe")
help_readme.invoke("help", "readme")

#-------------------------------------------------------------------------------
tip_cmd = flow.describe.Command()
tip_cmd.source("cmds/tips.py", "Tips")
tip_cmd.invoke("tip")
tip_cmd.prefix("$")

#-------------------------------------------------------------------------------
debug_manifest = flow.describe.Command()
debug_manifest.source("cmds/debug.py", "Debug")
debug_manifest.invoke("debug", "manifest")
debug_manifest.prefix("$")

debug_tools = flow.describe.Command()
debug_tools.source("cmds/debug.py", "Tools")
debug_tools.invoke("debug", "tools")
debug_tools.prefix("$")

debug_sha1s = flow.describe.Command()
debug_sha1s.source("cmds/debug.py", "Sha1s")
debug_sha1s.invoke("debug", "tools", "sha1s")
debug_sha1s.prefix("$")

debug_tool_updates = flow.describe.Command()
debug_tool_updates.source("cmds/debug.py", "ToolUpdates")
debug_tool_updates.invoke("debug", "tools", "updates")
debug_tool_updates.prefix("$")

debug_args = flow.describe.Command()
debug_args.source("cmds/debug.py", "Arguments")
debug_args.invoke("debug", "args")
debug_args.prefix("$")

debug_invalidate = flow.describe.Command()
debug_invalidate.source("cmds/debug.py", "Invalidate")
debug_invalidate.invoke("debug", "invalidate")
debug_invalidate.prefix("$")

debug_paths = flow.describe.Command()
debug_paths.source("cmds/debug.py", "Paths")
debug_paths.invoke("debug", "paths")
debug_paths.prefix("$")

debug_browse = flow.describe.Command()
debug_browse.source("cmds/debug.py", "Browse")
debug_browse.invoke("debug", "browse")
debug_browse.prefix("$")

debug_wipe = flow.describe.Command()
debug_wipe.source("cmds/debug.py", "Wipe")
debug_wipe.invoke("debug", "wipe")
debug_wipe.prefix("$")

debug_zzz = flow.describe.Command()
debug_zzz.source("cmds/zzz.py", "Zzz")
debug_zzz.invoke("zzz")

#-------------------------------------------------------------------------------
theme_set = flow.describe.Command()
theme_set.source("cmds/theme.py", "Set")
theme_set.invoke("ushell", "theme", "apply")

theme_random = flow.describe.Command()
theme_random.source("cmds/theme.py", "Random")
theme_random.invoke("ushell", "theme", "random")

theme_showcase = flow.describe.Command()
theme_showcase.source("cmds/theme.py", "Showcase")
theme_showcase.invoke("ushell", "theme", "showcase")

theme_print = flow.describe.Command()
theme_print.source("cmds/theme.py", "Print")
theme_print.invoke("ushell", "theme", "print")

#-------------------------------------------------------------------------------
complete = flow.describe.Command()
complete.source("cmds/complete.py", "Complete")
complete.invoke("complete")
complete.prefix("$")

#-------------------------------------------------------------------------------
prompt = flow.describe.Command()
prompt.source("prompt.py", "Prompt")
prompt.invoke("prompt")
prompt.prefix("$")

#-------------------------------------------------------------------------------
boot = flow.describe.Command()
boot.source("boot.py", "Boot")
boot.invoke("boot")
boot.prefix("$")



#-------------------------------------------------------------------------------
channel = flow.describe.Channel()
channel.version("1")
