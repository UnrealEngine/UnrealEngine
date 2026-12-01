#!/usr/bin/env bash
# ue_remote_console.sh -- one-click launcher (macOS / Linux).
# First run: creates .venv/ next to this script and installs requirements.txt.
# Later runs: fast path straight to the tool (stamp compare via cmp).
#
# Mirrors ue_remote_console.bat for Unix shells.

set -euo pipefail

# Resolve the directory of this script, following symlinks.
SOURCE="${BASH_SOURCE[0]}"
while [ -h "$SOURCE" ]; do
    DIR="$(cd -P "$(dirname "$SOURCE")" >/dev/null 2>&1 && pwd)"
    SOURCE="$(readlink "$SOURCE")"
    [[ "$SOURCE" != /* ]] && SOURCE="$DIR/$SOURCE"
done
SCRIPT_DIR="$(cd -P "$(dirname "$SOURCE")" >/dev/null 2>&1 && pwd)"

VENV_DIR="$SCRIPT_DIR/.venv"
VENV_PY="$VENV_DIR/bin/python"
REQ="$SCRIPT_DIR/requirements.txt"
STAMP="$VENV_DIR/.requirements.stamp"
MAIN="$SCRIPT_DIR/ue_remote_console.py"

# Fast path: venv exists and its stamp matches the current requirements.
if [ -x "$VENV_PY" ] && [ -f "$STAMP" ] && cmp -s "$REQ" "$STAMP"; then
    exec "$VENV_PY" "$MAIN" "$@"
fi

# Find a bootstrap interpreter. Prefer the UE-bundled Python (this script lives
# at Engine/Extras/UnrealRemoteConsole), then fall back to the system.
find_python() {
    local ue_py=""
    local versions="$SCRIPT_DIR/../../Source/ThirdParty/Python3/python_versions.sh"
    if [ -f "$versions" ]; then
        local plat=Linux
        [ "$(uname)" = "Darwin" ] && plat=Mac
        . "$versions"
        python_versions $plat >/dev/null 2>&1 && ue_py="$PYTHON_EXE"
    fi
    if [ -n "$ue_py" ] && [ -x "$ue_py" ]; then echo "$ue_py"; return 0; fi
    if command -v python3 >/dev/null 2>&1; then command -v python3; return 0; fi
    if command -v python  >/dev/null 2>&1; then command -v python;  return 0; fi
    return 1
}

if ! BOOT_PY="$(find_python)"; then
    echo "[ue_remote_console] ERROR: No Python interpreter found." >&2
    echo "Install Python 3.9+ from https://www.python.org or run from within a UE tree." >&2
    exit 1
fi

if [ ! -x "$VENV_PY" ]; then
    echo "[ue_remote_console] Creating virtual environment in .venv ..." >&2
    if ! "$BOOT_PY" -m venv "$VENV_DIR"; then
        echo "[ue_remote_console] ERROR: Failed to create venv with $BOOT_PY." >&2
        exit 1
    fi
fi

echo "[ue_remote_console] Installing requirements ..." >&2
if ! "$VENV_PY" -m pip install --disable-pip-version-check -q -r "$REQ"; then
    echo "[ue_remote_console] ERROR: pip install failed." >&2
    exit 1
fi

# Stamp is a regenerable cache; keep it writable even though the Perforce-synced
# requirements.txt it is copied from is read-only.
cp -f "$REQ" "$STAMP"
chmod u+w "$STAMP" 2>/dev/null || true

exec "$VENV_PY" "$MAIN" "$@"
