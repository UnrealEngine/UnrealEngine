#!/bin/bash
# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#
# Build and install the browser-based UGS UI and CLI from a synced workspace on macOS.
# Usage: ./install-mac.sh [--no-build] [--no-pin] [--prefix DIR] [--app-dir DIR]
# Installs in ~/Applications and pins to the Dock; launchers default to ~/.local/bin.
# Requires .NET 10, Xcode command line tools, python3, and p4 on PATH.
set -euo pipefail

DO_BUILD=1
PIN_TO_DOCK=1
PREFIX="$HOME/.local"
APP_DIR="$HOME/Applications"
while [ $# -gt 0 ]; do
	case "$1" in
		--no-build) DO_BUILD=0 ;;
		--no-pin) PIN_TO_DOCK=0 ;;
		--prefix|--app-dir)
			if [ $# -lt 2 ] || [ -z "$2" ]; then
				echo "ERROR: $1 requires a directory." >&2; exit 1
			fi
			if [ "$1" = --prefix ]; then PREFIX="$2"; else APP_DIR="$2"; fi
			shift ;;
		-h|--help) sed -n '2,7p' "$0"; exit 0 ;;
		*) echo "Unknown option: $1" >&2; exit 1 ;;
	esac
	shift
done

if [ "$(uname -s)" != Darwin ]; then
	echo "ERROR: this installer requires macOS. Use install-linux.sh on Linux." >&2; exit 1
fi
if ! command -v python3 >/dev/null 2>&1; then
	echo "ERROR: python3 is required to write the app bundle metadata." >&2; exit 1
fi

if ! /usr/bin/xcrun --find swiftc >/dev/null 2>&1; then
	echo "ERROR: install Xcode command line tools (xcode-select --install) for the native Mac window." >&2; exit 1
fi

UI_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
UGS_DIR="$(cd "$UI_DIR/.." && pwd)"
WORKSPACE_ROOT="$(cd "$UI_DIR/../../../../.." && pwd)"
DOTNET="$(command -v dotnet || true)"
if [ -n "${DOTNET_ROOT:-}" ] && [ -x "$DOTNET_ROOT/dotnet" ]; then
	DOTNET="$DOTNET_ROOT/dotnet"
elif [ -z "$DOTNET" ] && [ -x "$HOME/.dotnet/dotnet" ]; then
	DOTNET="$HOME/.dotnet/dotnet"
fi
if [ -z "$DOTNET" ] || ! "$DOTNET" --list-sdks | grep -q '^10\.'; then
	echo "ERROR: install the .NET 10 SDK, or set DOTNET_ROOT to its installation directory." >&2; exit 1
fi
# Resolve Homebrew's symlink so Finder-launched apphosts can locate the same runtime as the build.
DOTNET="$(python3 -c 'import pathlib,sys; print(pathlib.Path(sys.argv[1]).resolve())' "$DOTNET")"
export DOTNET_ROOT="$(dirname "$DOTNET")"
P4_BIN="$(command -v p4 || true)"
if [ -z "$P4_BIN" ]; then
	echo "ERROR: install the Perforce p4 CLI and put it on PATH, then rerun." >&2; exit 1
fi
P4_DIR="$(cd "$(dirname "$P4_BIN")" && pwd)"

echo "Building UnrealGameSync for macOS from $WORKSPACE_ROOT"
if [ "$DO_BUILD" = 1 ]; then
	export DOTNET_CLI_TELEMETRY_OPTOUT=1 DOTNET_NOLOGO=1
	"$DOTNET" build "$UGS_DIR/UnrealGameSyncCmd/UnrealGameSyncCmd.csproj" -c Development --nologo -v quiet
	"$DOTNET" build "$UI_DIR/UnrealGameSyncUi.csproj" -c Development --nologo -v quiet
fi
for binary in "$UGS_DIR/UnrealGameSyncCmd/bin/Development/net10.0/ugs.dll" "$UI_DIR/bin/Development/net10.0/ugs-ui.dll"; do
	if [ ! -f "$binary" ]; then
		echo "ERROR: $binary is missing. Run the installer without --no-build." >&2; exit 1
	fi
done

mkdir -p "$PREFIX/bin" "$APP_DIR"
PREFIX="$(cd "$PREFIX" && pwd)"
APP_DIR="$(cd "$APP_DIR" && pwd)"
APP="$APP_DIR/UnrealGameSync.app"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
cp -f "$UI_DIR/MacTooltips.js" "$APP/Contents/Resources/MacTooltips.js"

# printf %q keeps spaces, quotes and shell metacharacters in installation paths literal.
for tool in ugs ugs-ui; do
	if [ "$tool" = ugs ]; then PROJECT=UnrealGameSyncCmd; else PROJECT=UnrealGameSyncUi; fi
	{
		echo '#!/bin/bash'
		printf 'export DOTNET_ROOT=%q\n' "$DOTNET_ROOT"
		printf 'export PATH=%q:"$PATH"\n' "$PREFIX/bin:$P4_DIR:/opt/homebrew/bin:/usr/local/bin"
		printf 'UGS_DEFAULT_WORKSPACE=%q\n' "$WORKSPACE_ROOT"
		echo 'UGS_WORKSPACE="${UGS_WORKSPACE:-$UGS_DEFAULT_WORKSPACE}"'
		printf 'exec %q "$UGS_WORKSPACE/Engine/Source/Programs/UnrealGameSync/%s/bin/Development/net10.0/%s.dll" "$@"\n' "$DOTNET" "$PROJECT" "$tool"
	} > "$PREFIX/bin/$tool"
done

{
	echo '#!/bin/bash'
	echo 'set -euo pipefail'
	printf 'UGS_DEFAULT_WORKSPACE=%q\n' "$WORKSPACE_ROOT"
	printf 'UGS_UI_LAUNCHER=%q\n' "$PREFIX/bin/ugs-ui"
	cat <<'LAUNCHER'
PORT="${UGS_UI_PORT:-6780}"
case "$PORT" in ''|*[!0-9]*) echo 'UGS_UI_PORT must be a port number.' >&2; exit 1 ;; esac
if [ "$PORT" -lt 1 ] || [ "$PORT" -gt 65535 ]; then
	echo 'UGS_UI_PORT must be between 1 and 65535.' >&2; exit 1
fi
URL="http://127.0.0.1:$PORT"
LOG_DIR="$HOME/Library/Logs/UnrealGameSync"
mkdir -p "$LOG_DIR"
ready() { /usr/bin/curl --noproxy '*' --silent --fail --max-time 1 "$URL/api/projects" >/dev/null 2>&1; }
if ! ready; then
	cd "${UGS_WORKSPACE:-$UGS_DEFAULT_WORKSPACE}"
	nohup "$UGS_UI_LAUNCHER" -NoBrowser -Port="$PORT" >"$LOG_DIR/ugs-ui.log" 2>&1 </dev/null &
	for ((attempt=0; attempt<40; attempt++)); do
		if ready; then break; fi
		sleep 0.5
	done
	if ! ready; then
		echo "UGS could not start. See $LOG_DIR/ugs-ui.log" >&2
		exit 1
	fi
fi

printf '%s\n' "$URL/?theme=dark"
LAUNCHER
} > "$APP/Contents/Resources/start-server.sh"
{
	echo '#!/bin/bash'
	printf 'UGS_APP_BUNDLE=%q\n' "$APP"
	printf 'UGS_DEFAULT_WORKSPACE=%q\n' "$WORKSPACE_ROOT"
	echo 'exec /usr/bin/open -a "$UGS_APP_BUNDLE" --args --port "${UGS_UI_PORT:-6780}" --workspace "${UGS_WORKSPACE:-$UGS_DEFAULT_WORKSPACE}" "$@"'
} > "$PREFIX/bin/ugs-app"
chmod 755 "$PREFIX/bin/ugs" "$PREFIX/bin/ugs-ui" "$PREFIX/bin/ugs-app" "$APP/Contents/Resources/start-server.sh"

# Compile the tiny AppKit/WebKit host separately, including when --no-build skips .NET builds.
# Replace the executable atomically so reinstalling also works while the app is open.
/usr/bin/xcrun swiftc -swift-version 5 -O -framework AppKit -framework WebKit \
	"$UI_DIR/MacApp.swift" -o "$APP/Contents/MacOS/UnrealGameSync.new"
mv -f "$APP/Contents/MacOS/UnrealGameSync.new" "$APP/Contents/MacOS/UnrealGameSync"

ICON="$WORKSPACE_ROOT/Engine/Source/Runtime/Launch/Resources/Mac/UnrealEngine.icns"
if [ -f "$ICON" ]; then
	cp -f "$ICON" "$APP/Contents/Resources/UnrealGameSync.icns"
fi

python3 - "$APP" <<'PYTHON'
import pathlib, plistlib, sys
contents = pathlib.Path(sys.argv[1]) / "Contents"
metadata = dict(CFBundleExecutable="UnrealGameSync", CFBundleName="UnrealGameSync",
                CFBundleDisplayName="UnrealGameSync", CFBundleIdentifier="com.epicgames.unrealgamesync.ui",
                CFBundlePackageType="APPL", CFBundleVersion="2", CFBundleShortVersionString="1.1",
                NSHighResolutionCapable=True)
if (contents / "Resources/UnrealGameSync.icns").is_file():
    metadata["CFBundleIconFile"] = "UnrealGameSync.icns"
with (contents / "Info.plist").open("wb") as output:
    plistlib.dump(metadata, output)
PYTHON
/usr/bin/plutil -lint "$APP/Contents/Info.plist"
/usr/bin/codesign --force --sign - "$APP"

if [ "$PIN_TO_DOCK" = 1 ]; then
	# Update just persistent-apps through defaults so cfprefsd and the Dock see the same values.
	# Keep existing shortcuts and their order; reinstalling must not add another UGS icon.
	python3 - "$APP" <<'PYTHON'
import os, pathlib, plistlib, subprocess, sys, urllib.parse

app = pathlib.Path(sys.argv[1]).resolve()
result = subprocess.run(["/usr/bin/defaults", "export", "com.apple.dock", "-"],
                        check=True, capture_output=True)
entries = plistlib.loads(result.stdout).get("persistent-apps", [])
for entry in entries:
    data = entry.get("tile-data", {})
    url = data.get("file-data", {}).get("_CFURLString", "")
    if urllib.parse.unquote(urllib.parse.urlparse(url).path).rstrip("/") == str(app):
        print("UnrealGameSync is already pinned to the Dock.")
        break
else:
    tile = {"tile-type": "file-tile", "tile-data": {
        "file-data": {"_CFURLString": app.as_uri() + "/", "_CFURLStringType": 15},
        "file-label": "UnrealGameSync", "file-type": 41,
        "bundle-identifier": "com.epicgames.unrealgamesync.ui"}}
    subprocess.run(["/usr/bin/defaults", "write", "com.apple.dock", "persistent-apps",
                    "-array-add", plistlib.dumps(tile).decode()], check=True)
    subprocess.run(["/usr/bin/killall", "-u", str(os.getuid()), "Dock"],
                   check=False, capture_output=True)
    print("Pinned UnrealGameSync to the Dock.")
PYTHON
fi
# ---------------------------------------------------------------------- restart

# The launchers exec the freshly built dll straight, so an instance that is already running keeps serving
# the code it started with however many times this script is re-run. Stop it and let the bundle's own
# start-server.sh bring it back: that is the path the .app itself uses, it already waits for the port, and
# because it exits once the server is up this script is not left holding a child. Re-running the installer
# after a sync is then the whole update procedure - the page sees that the build behind it changed and
# reloads itself, which picks up the new html, css and js too.
UI_DLL="$UI_DIR/bin/Development/net10.0/ugs-ui.dll"

if ! command -v pgrep > /dev/null 2>&1; then
	echo
	echo "NOTE: 'pgrep' was not found, so a running UnrealGameSync could not be located. If one is open"
	echo "      it is still serving the previous build - quit and reopen it."
fi

# True when the pid no longer refers to anything that is still serving. kill -0 alone is not enough: it
# also succeeds for a zombie, which has exited but has not been reaped, and a background job launched from
# an interactive shell stays a zombie until that shell next returns to its prompt. Reading that as "still
# running" would skip the relaunch and leave nothing serving at all.
ugs_pid_gone() {
	if ! kill -0 "$1" 2>/dev/null; then
		return 0
	fi
	case "$(ps -o state= -p "$1" 2>/dev/null || true)" in
		*Z*) return 0 ;;
	esac
	return 1
}

for pid in $(pgrep -f "$UI_DLL" 2>/dev/null || true); do
	# Guarded because ps exits non-zero when the pid is gone, which pipefail would turn into an aborted
	# installer: pgrep listed the process a moment ago and it is free to exit on its own in between.
	args="$(ps -o args= -p "$pid" 2>/dev/null || true)"
	if [ -z "$args" ]; then
		continue
	fi

	# pgrep -f matches any command line that merely contains the path, so an editor, a grep or a shell
	# one-liner mentioning it all show up here - and killing those would be a nasty surprise. The server
	# runs as dotnet hosting the dll, so require that; there is no /proc/pid/exe to check against here.
	case "$(ps -o comm= -p "$pid" 2>/dev/null || true)" in
		dotnet|*/dotnet) ;;
		*) continue ;;
	esac
	# Only the port is carried across the restart here, because the relaunch goes through the bundle's
	# start-server.sh and that takes UGS_UI_PORT and UGS_WORKSPACE only. An instance started with a
	# non-default -UgsPath= comes back on the default; install-linux.sh reuses the full argv instead.
	#
	# Take the port from the socket the process is actually listening on rather than from its arguments.
	# ps joins arguments with spaces and macOS has no /proc/pid/cmdline to recover the boundaries, so any
	# scrape of that string is guessable at best: a value containing a space is cut in half, and a value
	# containing the text " -Port=6781 " is indistinguishable from the real argument. The listening socket
	# is the thing being restarted anyway, so ask the kernel. Falls back to the scrape, then to the
	# default, so a missing or differently formatted lsof only costs accuracy on a non-default port.
	port="$(lsof -a -p "$pid" -iTCP -sTCP:LISTEN -P -n 2>/dev/null | sed -n 's/.*:\([0-9]\{1,5\}\) (LISTEN).*/\1/p' | head -1 || true)"
	if [ -z "$port" ]; then
		port="$(printf '%s\n' "$args" | sed -n 's/.*[[:space:]]-Port=\([0-9]\{1,5\}\)\([[:space:]].*\)\{0,1\}$/\1/p' | head -1 || true)"
	fi
	case "$port" in
		''|*[!0-9]*) port=6780 ;;
	esac
	if [ "$port" -lt 1 ] || [ "$port" -gt 65535 ]; then
		port=6780
	fi

	echo
	echo "Restarting the running UnrealGameSync UI (pid $pid, port $port) ..."
	kill "$pid" 2>/dev/null || true

	# Wait for the process itself to go, not for the port to stop answering. start-server.sh only starts
	# a server when its own readiness check fails, so if the kill did not take - or shutdown outlasted
	# this loop - it would find the old server answering, start nothing, exit 0, and the success message
	# below would be reported over a process still serving the previous build.
	exited=0
	for _ in $(seq 1 40); do
		if ugs_pid_gone "$pid"; then
			exited=1
			break
		fi
		sleep 0.25
	done
	if [ "$exited" != "1" ]; then
		echo "  WARNING: pid $pid is still running, so it was left alone and is still serving the" >&2
		echo "           previous build. Quit UnrealGameSync and re-run this script." >&2
		continue
	fi

	if UGS_UI_PORT="$port" "$APP/Contents/Resources/start-server.sh" >/dev/null; then
		echo "  Serving again on http://127.0.0.1:$port/"
		echo "  The open window reloads itself on its next poll, within about 15 seconds."
	else
		echo "  WARNING: it did not come back up. See $HOME/Library/Logs/UnrealGameSync/ugs-ui.log" >&2
	fi
done

echo
echo "Installed $APP"
echo "Open it in Finder, or run $PREFIX/bin/ugs-app. Add your .uproject with + in the tab strip."
echo "CLI: $PREFIX/bin/ugs (add $PREFIX/bin to PATH to run ugs directly)."
echo "Log: $HOME/Library/Logs/UnrealGameSync/ugs-ui.log"
echo "This installation runs from $WORKSPACE_ROOT; keep that workspace available."
