#!/usr/bin/env bash
#
# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#
# Installs the cross-platform UnrealGameSync UI (UnrealGameSyncUi) and the ugs command line tool on
# Linux, for a workspace that has already been synced. Builds both tools, installs launchers, the
# application icon and a desktop entry, so UGS can be started from the desktop like a native app.
#
# Run it from anywhere; it locates the workspace from its own path:
#     Engine/Source/Programs/UnrealGameSync/UnrealGameSyncUi/install-linux.sh
#
# Options:
#     --pin          also pin UnrealGameSync to the GNOME dock
#     --no-build     skip the build step (use existing binaries)
#     --prefix DIR   install launchers/icons under DIR instead of ~/.local
#
set -euo pipefail

PIN_TO_DOCK=0
DO_BUILD=1
PREFIX="$HOME/.local"

while [ $# -gt 0 ]; do
	case "$1" in
		--pin) PIN_TO_DOCK=1 ;;
		--no-build) DO_BUILD=0 ;;
		--prefix) PREFIX="$2"; shift ;;
		-h|--help) sed -n '3,20p' "$0"; exit 0 ;;
		*) echo "Unknown option: $1" >&2; exit 1 ;;
	esac
	shift
done

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
UI_DIR="$SCRIPT_DIR"
UGS_DIR="$(cd "$UI_DIR/.." && pwd)"
WORKSPACE_ROOT="$(cd "$UI_DIR/../../../../.." && pwd)"

if [ ! -d "$WORKSPACE_ROOT/Engine" ]; then
	echo "ERROR: expected an Engine directory at $WORKSPACE_ROOT" >&2
	echo "       Run this script from its location inside a synced workspace." >&2
	exit 1
fi

echo "UnrealGameSync (Linux) install"
echo "  workspace : $WORKSPACE_ROOT"
echo "  prefix    : $PREFIX"
echo

# ---------------------------------------------------------------- prerequisites

if ! command -v p4 > /dev/null 2>&1; then
	echo "WARNING: 'p4' is not on PATH. UGS drives Perforce through it."
	echo "         Download the Linux p4 binary from Perforce and put it on PATH, then re-run."
fi

if ! command -v python3 > /dev/null 2>&1; then
	echo "ERROR: python3 is required (used to extract the application icon)." >&2
	exit 1
fi

# The .NET SDK. UGS targets net10.0; install a user-local SDK if a suitable one is missing.
export DOTNET_ROOT="${DOTNET_ROOT:-$HOME/.dotnet}"
DOTNET="$DOTNET_ROOT/dotnet"
if command -v dotnet > /dev/null 2>&1 && dotnet --list-sdks 2>/dev/null | grep -q '^10\.'; then
	DOTNET="$(command -v dotnet)"
	echo "Using existing .NET SDK: $($DOTNET --version)"
elif [ -x "$DOTNET" ] && "$DOTNET" --list-sdks 2>/dev/null | grep -q '^10\.'; then
	echo "Using user-local .NET SDK: $("$DOTNET" --version)"
else
	echo "Installing a user-local .NET 10 SDK into $DOTNET_ROOT ..."
	tmp_script="$(mktemp)"
	# --fail matters: without it curl writes the body of a 404, a proxy error or a captive-portal login
	# page to the file and still exits 0, and the next line would run that HTML through bash.
	if ! curl -fsSL -o "$tmp_script" https://dot.net/v1/dotnet-install.sh; then
		rm -f "$tmp_script"
		echo "ERROR: could not download https://dot.net/v1/dotnet-install.sh" >&2
		echo "       Install a .NET 10 SDK yourself, or point DOTNET_ROOT at one, then re-run." >&2
		exit 1
	fi
	bash "$tmp_script" --channel 10.0 --install-dir "$DOTNET_ROOT" --no-path
	rm -f "$tmp_script"
	DOTNET="$DOTNET_ROOT/dotnet"
fi

# ---------------------------------------------------------------------- build

CMD_BIN="$UGS_DIR/UnrealGameSyncCmd/bin/Development/net10.0/ugs"
UI_BIN="$UI_DIR/bin/Development/net10.0/ugs-ui"

if [ "$DO_BUILD" = "1" ]; then
	echo
	echo "Building ugs and ugs-ui ..."
	export DOTNET_CLI_TELEMETRY_OPTOUT=1 DOTNET_NOLOGO=1
	"$DOTNET" build "$UGS_DIR/UnrealGameSyncCmd/UnrealGameSyncCmd.csproj" -c Development --nologo -v quiet
	"$DOTNET" build "$UI_DIR/UnrealGameSyncUi.csproj" -c Development --nologo -v quiet
fi

for binary in "$CMD_BIN" "$UI_BIN"; do
	if [ ! -x "$binary" ]; then
		echo "ERROR: $binary was not produced. Build the tools before installing." >&2
		exit 1
	fi
done

# ------------------------------------------------------------------ launchers

mkdir -p "$PREFIX/bin"

cat > "$PREFIX/bin/ugs" <<EOF
#!/usr/bin/env bash
# Launcher for the UnrealGameSync command line tool. The apphost needs DOTNET_ROOT when the SDK is
# installed user-locally.
export DOTNET_ROOT="\${DOTNET_ROOT:-$DOTNET_ROOT}"
UGS_WORKSPACE="\${UGS_WORKSPACE:-$WORKSPACE_ROOT}"
exec "\$UGS_WORKSPACE/Engine/Source/Programs/UnrealGameSync/UnrealGameSyncCmd/bin/Development/net10.0/ugs" "\$@"
EOF

cat > "$PREFIX/bin/ugs-ui" <<EOF
#!/usr/bin/env bash
# Serves the UnrealGameSync UI on 127.0.0.1. Run from inside a UGS workspace.
export DOTNET_ROOT="\${DOTNET_ROOT:-$DOTNET_ROOT}"
# The UI shells out to 'ugs' for every sync. When it is started from the desktop entry the session
# PATH may not include the launcher directory, so put it there explicitly.
export PATH="$PREFIX/bin:\$PATH"
UGS_WORKSPACE="\${UGS_WORKSPACE:-$WORKSPACE_ROOT}"
exec "\$UGS_WORKSPACE/Engine/Source/Programs/UnrealGameSync/UnrealGameSyncUi/bin/Development/net10.0/ugs-ui" "\$@"
EOF

cat > "$PREFIX/bin/ugs-app" <<EOF
#!/usr/bin/env bash
# Starts the UnrealGameSync UI as a desktop application: brings up the local server if needed, then
# opens it in a chromeless browser window with its own WM_CLASS so the dock treats it as an app.
set -u

PORT="\${UGS_UI_PORT:-6780}"
WORKSPACE="\${UGS_WORKSPACE:-$WORKSPACE_ROOT}"
URL="http://127.0.0.1:\${PORT}/?theme=dark"
export DOTNET_ROOT="\${DOTNET_ROOT:-$DOTNET_ROOT}"

if ! (exec 3<>"/dev/tcp/127.0.0.1/\${PORT}") 2>/dev/null; then
	cd "\$WORKSPACE" || { echo "No workspace at \$WORKSPACE" >&2; exit 1; }
	setsid nohup "$PREFIX/bin/ugs-ui" -NoBrowser -Port="\$PORT" >"\${TMPDIR:-/tmp}/ugs-ui.log" 2>&1 </dev/null &
	for _ in \$(seq 1 40); do
		(exec 3<>"/dev/tcp/127.0.0.1/\${PORT}") 2>/dev/null && break
		sleep 0.5
	done
fi

# Prefer a Chromium-based browser: --app gives a window with no tabs or address bar. Firefox has no
# equivalent, so fall back to a normal window there.
for browser in chromium chromium-browser google-chrome microsoft-edge brave-browser; do
	if command -v "\$browser" > /dev/null 2>&1; then
		exec "\$browser" --app="\$URL" --class=UnrealGameSync \\
			--user-data-dir="\$HOME/.local/share/ugs-ui/browser-profile" \\
			--window-size=1600,1000 --no-first-run --no-default-browser-check "\$@"
	fi
done

echo "No Chromium-based browser found; opening in the default browser instead." >&2
exec xdg-open "\$URL"
EOF

chmod 755 "$PREFIX/bin/ugs" "$PREFIX/bin/ugs-ui" "$PREFIX/bin/ugs-app"
echo "Installed launchers: ugs, ugs-ui, ugs-app -> $PREFIX/bin"

case ":$PATH:" in
	*":$PREFIX/bin:"*) ;;
	*) echo "NOTE: $PREFIX/bin is not on your PATH. Add it to ~/.profile to use 'ugs' directly." ;;
esac

# ----------------------------------------------------------------------- icon

# gtk-update-icon-cache refuses to index a theme directory without an index.theme, and GNOME will not
# find the icons. A per-user hicolor theme usually does not exist yet, so write a minimal one. Both the
# UGS icon and the tool icons below go into it.
if [ ! -f "$PREFIX/share/icons/hicolor/index.theme" ]; then
	mkdir -p "$PREFIX/share/icons/hicolor"
	{
		echo "[Icon Theme]"
		echo "Name=Hicolor"
		echo "Comment=Fallback icon theme"
		echo "Directories=16x16/apps,22x22/apps,24x24/apps,32x32/apps,48x48/apps,64x64/apps,128x128/apps,256x256/apps"
		for size in 16 22 24 32 48 64 128 256; do
			echo
			echo "[${size}x${size}/apps]"
			echo "Size=$size"
			echo "Context=Applications"
			echo "Type=Fixed"
		done
	} > "$PREFIX/share/icons/hicolor/index.theme"
fi

# The Unreal icon ships as a Windows .ico. Several Linux ICO loaders decode its 32-bit DIB entries
# incorrectly (producing noise), so take the embedded PNG entry and scale that instead.
ICON_SRC="$UGS_DIR/UnrealGameSync/Resources/Icon.ico"
if [ -f "$ICON_SRC" ]; then
	ICON_SRC="$ICON_SRC" PREFIX="$PREFIX" python3 - <<'PYTHON'
import os, struct, pathlib

src = pathlib.Path(os.environ["ICON_SRC"])
prefix = pathlib.Path(os.environ["PREFIX"])
data = src.read_bytes()

_, _, count = struct.unpack_from("<HHH", data, 0)
best = None
for i in range(count):
    width, height, _, _, _, _, size, offset = struct.unpack_from("<BBBBHHII", data, 6 + i * 16)
    if data[offset:offset + 4] == b"\x89PNG":
        best = data[offset:offset + size]

if best is None:
    # Exit 0 deliberately. SystemExit with a message exits 1, and under 'set -e' that would abort the
    # install here - before the desktop entry, the icon caches and the closing summary - which is the
    # opposite of what "leaving the icon uninstalled" promises.
    print("no embedded PNG in the icon; leaving the icon uninstalled")
    raise SystemExit(0)

try:
    import gi
    gi.require_version("GdkPixbuf", "2.0")
    from gi.repository import GdkPixbuf
except Exception:
    # Without GdkPixbuf, install the single 256px PNG; themes will scale it.
    target = prefix / "share/icons/hicolor/256x256/apps"
    target.mkdir(parents=True, exist_ok=True)
    (target / "unrealgamesync.png").write_bytes(best)
    print("Installed icon at 256x256 (install python3-gi for other sizes)")
    raise SystemExit(0)

tmp = prefix / "share/icons/hicolor/256x256/apps"
tmp.mkdir(parents=True, exist_ok=True)
source_icon = tmp / "unrealgamesync.png"
source_icon.write_bytes(best)

for size in (16, 22, 24, 32, 48, 64, 128, 256):
    directory = prefix / f"share/icons/hicolor/{size}x{size}/apps"
    directory.mkdir(parents=True, exist_ok=True)
    GdkPixbuf.Pixbuf.new_from_file_at_size(str(source_icon), size, size).savev(
        str(directory / "unrealgamesync.png"), "png", [], [])
print("Installed icon at 8 sizes")
PYTHON
else
	echo "NOTE: $ICON_SRC not found; the desktop entry will use a generic icon."
fi

# --------------------------------------------------------------- desktop entry

DESKTOP_DIR="$PREFIX/share/applications"
mkdir -p "$DESKTOP_DIR"

# GNOME matches a window to this entry for its dock icon. Under X11 StartupWMClass does it: ugs-app
# passes --class=UnrealGameSync. A native Wayland Chrome ignores --class and derives the app_id from
# the --app URL's host and path and the profile instead - chrome-127.0.0.1__-Default, whatever the
# port - and GNOME matches that against the entry's file name. So when ugs-app will pick Google Chrome
# (it takes the first browser in this same order), name the entry after that app_id and both kinds of
# session match the one entry, pinned or not. Other Chromium browsers brand the prefix differently and
# are not verified, so they keep the plain name and match under X11 only.
DESKTOP_ID="unrealgamesync"
for browser in chromium chromium-browser google-chrome microsoft-edge brave-browser; do
	if command -v "$browser" > /dev/null 2>&1; then
		[ "$browser" = "google-chrome" ] && DESKTOP_ID="chrome-127.0.0.1__-Default"
		break
	fi
done
OTHER_DESKTOP_IDS=()
for id in unrealgamesync chrome-127.0.0.1__-Default; do
	if [ "$id" != "$DESKTOP_ID" ]; then
		OTHER_DESKTOP_IDS+=("$id")
		rm -f "$DESKTOP_DIR/$id.desktop"
	fi
done

cat > "$DESKTOP_DIR/$DESKTOP_ID.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=UnrealGameSync
GenericName=Perforce Sync Tool
Comment=Sync and inspect Unreal Engine streams from Perforce
Exec=$PREFIX/bin/ugs-app
Icon=unrealgamesync
Terminal=false
Categories=Development;RevisionControl;
Keywords=ugs;unreal;perforce;sync;
StartupNotify=true
StartupWMClass=UnrealGameSync
EOF
chmod 644 "$DESKTOP_DIR/$DESKTOP_ID.desktop"

# ----------------------------------------------------------- tool desktop entries

# GNOME takes a window's dock icon from the desktop entry it matches - the Wayland app_id against the
# entry's file name, or the X11 WM_CLASS against StartupWMClass - and ignores the icon the window sets.
# The tools UGS opens ship no desktop entries, so they show a generic gear. These entries exist to be
# matched: NoDisplay keeps them out of the application grid, since the tools are opened from UGS and
# ZenDashboard is only there once UGS has built it.
#   ZenDashboard   SDL3 uses the executable name as the app_id: ZenDashboard.
#   UbaVisualizer  Sets app_id com.epicgames.UbaVisualizer on Wayland, WM_CLASS UbaVisualizer on X11.
#   SubmitTool     SDL uses the executable name: SubmitTool. Launched from P4V after UGS installs it.
ZEN_ICON_SRC="$WORKSPACE_ROOT/Engine/Source/Programs/ZenDashboard/Resources/Linux/ZenDashboard.png"
UBA_ICON_SRC="$WORKSPACE_ROOT/Engine/Source/Programs/UnrealBuildAccelerator/Source/Visualizer/Resources/Windows/UbaVisualizer.ico"
SUBMIT_ICON_DIR="$WORKSPACE_ROOT/Engine/Source/Programs/SubmitTool/Private/Platforms/Windows/Resources/SubmitTool"

ZEN_ICON_SRC="$ZEN_ICON_SRC" UBA_ICON_SRC="$UBA_ICON_SRC" SUBMIT_ICON_DIR="$SUBMIT_ICON_DIR" PREFIX="$PREFIX" python3 - <<'PYTHON'
import os, struct, pathlib, zlib

prefix = pathlib.Path(os.environ["PREFIX"])

def install(name, size, png):
    directory = prefix / f"share/icons/hicolor/{size}x{size}/apps"
    directory.mkdir(parents=True, exist_ok=True)
    (directory / f"{name}.png").write_bytes(png)

def encode_png(width, height, rgba_rows):
    def chunk(kind, payload):
        return struct.pack(">I", len(payload)) + kind + payload + struct.pack(">I", zlib.crc32(kind + payload))
    raw = b"".join(b"\0" + row for row in rgba_rows)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))

# ZenDashboard ships a 256px PNG for Linux; scale it when GdkPixbuf is there, as for the UGS icon.
zen = pathlib.Path(os.environ["ZEN_ICON_SRC"])
if zen.is_file():
    install("zendashboard", 256, zen.read_bytes())
    try:
        import gi
        gi.require_version("GdkPixbuf", "2.0")
        from gi.repository import GdkPixbuf
        for size in (16, 22, 24, 32, 48, 64, 128):
            directory = prefix / f"share/icons/hicolor/{size}x{size}/apps"
            directory.mkdir(parents=True, exist_ok=True)
            GdkPixbuf.Pixbuf.new_from_file_at_size(str(zen), size, size).savev(
                str(directory / "zendashboard.png"), "png", [], [])
    except Exception:
        pass
    print("Installed ZenDashboard icon")
else:
    print(f"NOTE: {zen} not found; ZenDashboard keeps the generic icon.")

# The UbaVisualizer icon has only 32-bit DIB entries, which is what the ICO loaders get wrong, so decode
# them here the way the visualizer does for its X11 icon: a BITMAPINFOHEADER whose height counts the
# colour and mask planes together, then bottom-up BGRA rows. The alpha makes the mask redundant.
uba = pathlib.Path(os.environ["UBA_ICON_SRC"])
installed = []
if uba.is_file():
    data = uba.read_bytes()
    _, _, count = struct.unpack_from("<HHH", data, 0)
    for i in range(count):
        _, _, _, _, _, _, size, offset = struct.unpack_from("<BBBBHHII", data, 6 + i * 16)
        if data[offset:offset + 4] == b"\x89PNG":
            width, height = struct.unpack(">II", data[offset + 16:offset + 24])
            png = data[offset:offset + size]
        else:
            header, width, height2, _, bits, compression = struct.unpack_from("<IiiHHI", data, offset)
            height = height2 // 2
            if header != 40 or bits != 32 or compression != 0 or width != height:
                continue
            stride = width * 4
            pixels = offset + header
            rows = []
            for y in range(height - 1, -1, -1):
                bgra = data[pixels + y * stride:pixels + (y + 1) * stride]
                rgba = bytearray(bgra)
                rgba[0::4], rgba[2::4] = bgra[2::4], bgra[0::4]
                rows.append(bytes(rgba))
            png = encode_png(width, height, rows)
        if width in (16, 22, 24, 32, 48, 64, 128, 256):
            install("ubavisualizer", width, png)
            installed.append(width)
if installed:
    print("Installed UbaVisualizer icon at " + ", ".join(f"{s}px" for s in sorted(installed)))
else:
    print(f"NOTE: no usable icon in {uba}; UbaVisualizer keeps the generic icon.")

# SubmitTool already has PNGs at six sizes; reuse them without an ICO decoder or image library.
submit = pathlib.Path(os.environ["SUBMIT_ICON_DIR"])
installed = []
for size in (16, 24, 32, 48, 128, 256):
    source = submit / f"icon_{size}x{size}.png"
    if source.is_file():
        install("submittool", size, source.read_bytes())
        installed.append(size)
if installed:
    print("Installed SubmitTool icon at " + ", ".join(f"{s}px" for s in installed))
else:
    print(f"NOTE: no icons in {submit}; SubmitTool keeps the generic icon.")
PYTHON

cat > "$DESKTOP_DIR/ZenDashboard.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=Zen Dashboard
Comment=Inspect and manage the local Unreal Zen Storage Server
Exec=$WORKSPACE_ROOT/Engine/Binaries/Linux/ZenDashboard
Icon=zendashboard
Terminal=false
Categories=Development;
NoDisplay=true
StartupWMClass=ZenDashboard
EOF

cat > "$DESKTOP_DIR/com.epicgames.UbaVisualizer.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=UBA Visualizer
Comment=Follow Unreal Build Accelerator builds
Exec=$WORKSPACE_ROOT/Engine/Binaries/Linux/UnrealBuildAccelerator/UbaVisualizer -listen
Icon=ubavisualizer
Terminal=false
Categories=Development;
NoDisplay=true
StartupWMClass=UbaVisualizer
EOF

cat > "$DESKTOP_DIR/SubmitTool.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=Submit Tool
Comment=Review and submit Perforce changelists
Exec="$HOME/.config/UnrealGameSync/Tools/SubmitTool/Linux/SubmitTool.sh"
Icon=submittool
Terminal=false
Categories=Development;
NoDisplay=true
StartupWMClass=SubmitTool
EOF
chmod 644 "$DESKTOP_DIR/ZenDashboard.desktop" "$DESKTOP_DIR/com.epicgames.UbaVisualizer.desktop" "$DESKTOP_DIR/SubmitTool.desktop"

command -v update-desktop-database > /dev/null 2>&1 && update-desktop-database "$DESKTOP_DIR" || true
command -v gtk-update-icon-cache > /dev/null 2>&1 && \
	gtk-update-icon-cache -f -t "$PREFIX/share/icons/hicolor" > /dev/null 2>&1 || true
echo "Installed desktop entries: $DESKTOP_ID, ZenDashboard, com.epicgames.UbaVisualizer, SubmitTool -> $DESKTOP_DIR"

# Pins with --pin, and also keeps an existing pin working when the entry was renamed above: a favorite
# pointing at the old name would otherwise be dropped from the dock along with the file.
if command -v gsettings > /dev/null 2>&1; then
	current="$(gsettings get org.gnome.shell favorite-apps 2>/dev/null || echo "[]")"
	result="$(python3 - "$current" "$PIN_TO_DOCK" "$DESKTOP_ID.desktop" "${OTHER_DESKTOP_IDS[@]/%/.desktop}" <<'PYTHON'
import ast, sys
current, pin, entry, others = sys.argv[1], sys.argv[2] == "1", sys.argv[3], sys.argv[4:]
apps = ast.literal_eval(current) if current.startswith("[") else []
updated = []
for app in apps:
    app = entry if app in others else app
    # Keep one, in case both names were pinned.
    if app not in updated:
        updated.append(app)
if pin and entry not in updated:
    updated.append(entry)
if updated == apps:
    print("unchanged")
elif any(app in others for app in apps):
    print("migrated")
else:
    print("pinned")
print(str(updated))
PYTHON
)"
	status="$(echo "$result" | head -n 1)"
	updated="$(echo "$result" | tail -n 1)"
	if [ "$status" != "unchanged" ]; then
		# Guarded: gsettings ships with glib, so the binary check above passes on desktops with no
		# org.gnome.shell schema, and an unguarded failure would take the summary below down with it.
		if gsettings set org.gnome.shell favorite-apps "$updated" 2>/dev/null; then
			[ "$status" = "pinned" ] && echo "Pinned to the dock." || echo "Updated the dock pin to $DESKTOP_ID.desktop."
		else
			echo "NOTE: could not update the dock (org.gnome.shell schema not available)."
		fi
	elif [ "$PIN_TO_DOCK" = "1" ]; then
		echo "Already pinned to the dock."
	fi
fi

# ---------------------------------------------------------------------- restart

# The launchers exec the binaries in bin/ straight, so an instance that is already running keeps serving
# the code it started with however many times this script is re-run. Restart it here, on whichever port it
# was using, so that re-running the installer after a sync is the whole update procedure. The page notices
# that the build behind it changed and reloads itself, which picks up the new html/css/js too.
# Finding a running instance needs pgrep, which is not in the prerequisites because everything else here
# works without it. Say so rather than skipping the restart in silence: the whole point of this section is
# that re-running the installer is all that is needed, and that would quietly stop being true.
if ! command -v pgrep > /dev/null 2>&1; then
	echo
	echo "NOTE: 'pgrep' is not installed (it comes with procps), so a running UnrealGameSync could not be"
	echo "      found. If one is open it is still serving the previous build - quit and reopen it."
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

RESTARTED=0
for pid in $(pgrep -f "$UI_BIN" 2>/dev/null || true); do
	# pgrep -f matches any command line that merely contains the path, so an editor, a grep or a shell
	# one-liner mentioning it all show up here - and killing those would be a nasty surprise. Only act on
	# a pid whose executable really is this binary.
	# The kernel reports the path already resolved, but with " (deleted)" appended once the file has been
	# replaced - which is exactly what the build above does whenever it relinks the apphost, so without
	# stripping it a server running the previous build is never restarted.
	running_exe="$(readlink "/proc/$pid/exe" 2>/dev/null || true)"
	if [ "${running_exe% (deleted)}" != "$(readlink -f "$UI_BIN" 2>/dev/null || true)" ]; then
		continue
	fi

	# The exact argv, NUL separated, so that an option value containing a space survives and so that a
	# process which has already exited is skipped - a zombie's cmdline reads empty. /proc rather than ps
	# because this script is Linux only.
	argv=()
	if [ -r "/proc/$pid/cmdline" ]; then
		mapfile -d '' -t argv < "/proc/$pid/cmdline" || true
	fi
	# Empty means the process has already exited; one element is a live instance started with no
	# arguments at all, which is what running the installed ugs-ui launcher bare gives, and it has to be
	# restarted like any other.
	if [ "${#argv[@]}" -lt 1 ]; then
		continue
	fi

	# Relaunch with the arguments it was started with, minus the program name, so that anything beyond
	# the port - -UgsPath= in particular - is carried over instead of quietly reverting to its default.
	opts=("${argv[@]:1}")
	case " ${opts[*]} " in
		*" -NoBrowser "*) ;;
		# The user already has a window open on this port; restarting must not open another.
		*) opts+=("-NoBrowser") ;;
	esac

	port=6780
	for opt in "${opts[@]}"; do
		case "$opt" in
			-Port=*) port="${opt#-Port=}" ;;
		esac
	done
	# Only used to report and to probe for readiness; the relaunch passes the original argument through.
	case "$port" in
		''|*[!0-9]*) port=6780 ;;
	esac

	echo
	echo "Restarting the running UnrealGameSync UI (pid $pid, port $port) ..."
	kill "$pid" 2>/dev/null || true

	# Wait for the process itself to go, not for the port to close. Watching the port would report
	# success against the old server whenever the kill did not take - it would still be answering, the
	# replacement could not bind, and nothing would actually have been updated.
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

	# 'setsid --fork' rather than a background job: it forks the server into its own session and returns,
	# so the server outlives this script and - the part that matters - the script has no child left to wait
	# on and can reach its summary. Backgrounding with & left it waiting here until the server exited.
	# Guarded so a failure to spawn falls through to the check below and its message, rather than ending
	# the installer before the summary.
	( cd "$WORKSPACE_ROOT" && setsid --fork "$PREFIX/bin/ugs-ui" "${opts[@]}" \
		> "${TMPDIR:-/tmp}/ugs-ui.log" 2>&1 </dev/null ) || true

	for _ in $(seq 1 40); do
		(exec 3<>"/dev/tcp/127.0.0.1/$port") 2>/dev/null && break
		sleep 0.25
	done

	if (exec 3<>"/dev/tcp/127.0.0.1/$port") 2>/dev/null; then
		echo "  Serving again on http://127.0.0.1:$port/"
		RESTARTED=1
	else
		echo "  WARNING: it did not come back up. See ${TMPDIR:-/tmp}/ugs-ui.log" >&2
	fi
done

if [ "$RESTARTED" = "1" ]; then
	echo "  The open window reloads itself on its next poll, within about 15 seconds."
fi

# --------------------------------------------------------------------- summary

cat <<EOF

Done. Next steps:

  1. p4 login                            (if you are not already logged in)
  2. Launch UnrealGameSync from the desktop, or run: ugs-app

     With no project set up yet the window opens empty: press + in the tab strip and give
     it the path to your .uproject. That is the whole setup, and it only has to be done
     once per workspace.

     The same thing from a terminal, if you would rather:

         cd $WORKSPACE_ROOT
         ugs init -Project=<Game>/<Game>.uproject

     Either way, name the project explicitly. A bare 'ugs init' resolves the
     *.uprojectdirs at the branch root instead, which scopes the CIS badges to the whole
     branch rather than to your game. A positional argument is read as a stream name, so
     -Project= names the project and the positional form creates a workspace from scratch:

         ugs init //Stream/Name -Project=<Game>/<Game>.uproject

The UI serves on 127.0.0.1:6780 and is not reachable from the network.
Command line equivalents: ugs sync, ugs filter, ugs status.
EOF
