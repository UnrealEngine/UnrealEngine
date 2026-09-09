# Copyright Epic Games, Inc. All Rights Reserved.

import flow.describe

#-------------------------------------------------------------------------------
clink = flow.describe.Tool()
clink.version("1.0.0a6")
#clink.payload("https://github.com/mridgers/clink/releases/download/$VERSION/clink-$VERSION.zip")
#clink.sha1("70289e92e3313a2b0e8dee801901eae61f8992a3")
clink.payload("https://www.dropbox.com/scl/fi/umxccnk4irsucu71z9keu/clink-1.0.0a6.7dc5c7.zip?rlkey=1l1f0u1gnt0mqertbpwc5zy2a&st=z6b9078t&dl=1")
clink.sha1("6dd8010ed2118ce032e5ab4ca3697aecdfdc600a")
clink.platform("win32")
clink.bin("clink_x64.exe")

#-------------------------------------------------------------------------------
fd = flow.describe.Tool()
fd.version("10.3.0")
fd.source("https://github.com/sharkdp/fd/releases/latest", "fd-v([0-9.]+)-x86_64")
fd.url("https://github.com/sharkdp/fd/releases/download/v$VERSION/fd-v$VERSION-")
fd.bundle(platform="win32",        payload="x86_64-pc-windows-msvc.zip",     bin="fd.exe", sha1="7b1aed3c07b66f78d18f7dc78bcfcace65ed0d63")
fd.bundle(platform="linux",        payload="x86_64-unknown-linux-musl.tar.gz", bin="fd",   sha1="d5d96a243e0aadd2134da55bc58a92af807c6824")
fd.bundle(platform="darwin-arm64", payload="aarch64-apple-darwin.tar.gz",    bin="fd",     sha1="badaba630be424401de80777e2d99a26ad05cecc")

#-------------------------------------------------------------------------------
fzf = flow.describe.Tool()
fzf.version("0.56.3")
fzf.source("https://github.com/junegunn/fzf/releases/latest", r"fzf-(\d+\.\d+\.\d+)-windows")
fzf.url("https://github.com/junegunn/fzf/releases/download/v$VERSION/fzf-$VERSION-")
fzf.bundle(platform="win32",        payload="windows_amd64.zip",   bin="fzf.exe", sha1="9dc22afb3a687b10eac57fe27f1a0e4d65c52944")
fzf.bundle(platform="linux",        payload="linux_amd64.tar.gz",  bin="fzf",     sha1="e8cc2ff14b0a39d1ba0c87e8f350557dcc56ac51")
fzf.bundle(platform="darwin-arm64", payload="darwin_arm64.tar.gz", bin="fzf",     sha1="59c4cb882cab45ee58586870a1a74022da43400c")

#-------------------------------------------------------------------------------
shell_cmd = flow.describe.Command()
shell_cmd.source("shell_cmd.py", "Cmd")
shell_cmd.invoke("boot")
shell_cmd.prefix("$")

#-------------------------------------------------------------------------------
shell_pwsh = flow.describe.Command()
shell_pwsh.source("shell_pwsh.py", "Pwsh")
shell_pwsh.invoke("boot")
shell_pwsh.prefix("$")

#-------------------------------------------------------------------------------
channel = flow.describe.Channel()
channel.version("1")
channel.parent("flow.core")
