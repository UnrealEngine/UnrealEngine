#!/bin/bash

# Seeds the repository horde-fixture-v1 on a Lore server. Runs in the image build.
# The history may change in place: the fixture is versioned together with the code that uses it. Rebuild the image after a change.

set -euo pipefail

REPO_NAME=horde-fixture-v1
SERVER=lore://127.0.0.1:41337
WORK=/tmp/fixture-work

# Keep CLI state out of the image and away from any service
export LORE_USE_SERVICE=0
export LORE_GLOBAL_PATH=/tmp/lore-global
export LORE_AUTH_PATH=/tmp/lore-auth

loreserver > /tmp/loreserver.log 2>&1 &
SERVER_PID=$!

# Wait for the HTTP health check (no curl in the image, so use bash's /dev/tcp)
healthy() {
	exec 3<>/dev/tcp/127.0.0.1/41339 || return 1
	printf 'GET /health_check HTTP/1.0\r\n\r\n' >&3
	head -n 1 <&3 | grep -q ' 200 '
}
for _ in $(seq 1 120); do
	if healthy 2>/dev/null; then break; fi
	sleep 0.5
done
healthy

mkdir -p "$WORK"
cd "$WORK"

# The gRPC port can open slightly after the health check passes, so retry the first command
for attempt in $(seq 1 30); do
	if lore repository create "$SERVER/$REPO_NAME"; then break; fi
	if [ "$attempt" = 30 ]; then exit 1; fi
	rm -rf "$WORK/.lore"
	sleep 1
done

# Writes a small text file with deterministic content
put() {
	mkdir -p "$(dirname "$1")"
	printf 'This is %s #%s\n' "$1" "$2" > "$1"
}

# Commits all changes under the workspace and pushes. Revisions are numbered from 1 per branch.
commit() {
	lore stage --scan .
	lore commit "$1"
	lore push
}

# 1. Initial import
put main.cpp 1
put main.h 1
put common.h 1
put unused.cpp 1
put Data/data.txt 1
put Source/A/B/c.cpp 1
mkdir -p Tools Excluded
printf '#!/bin/sh\necho run\n' > Tools/run.sh
chmod 644 Tools/run.sh
# About 300 KB of deterministic text
seq 1 50000 | head -c 300000 > Excluded/big.bin
commit "Initial import"

# 2. Edit main.cpp
put main.cpp 2
commit "Edit main.cpp"

# 3. Delete unused.cpp
rm unused.cpp
commit "Delete unused.cpp"

# 4. Rename common.h to shared.h
mv common.h shared.h
lore stage move common.h shared.h
commit "Rename common.h to shared.h"

# 5. Edit main.cpp and main.h, add .loreignore
put main.cpp 3
put main.h 2
printf '*.tmp\nIntermediate/\n' > .loreignore
commit "Edit main.cpp and main.h, add .loreignore"

# 6. Ignore Logs/, set the executable bit on Tools/run.sh (content unchanged), add an empty file
printf '*.tmp\nIntermediate/\nLogs/\n' > .loreignore
chmod 755 Tools/run.sh
: > Data/empty.txt
lore stage --scan .loreignore Data/empty.txt
lore stage Tools/run.sh
lore commit "Ignore Logs, make run.sh executable, add empty.txt"
lore push

# 7. Add Readme.txt
put Readme.txt 1
commit "Add Readme.txt"

# 8. Rename Readme.txt to README.txt (case only)
mv Readme.txt README.txt
lore stage move Readme.txt README.txt
commit "Rename Readme.txt to README.txt (case only)"

# 9. Branch preflight, forked at revision 3 of main
lore sync main@3 --force
lore branch create preflight
put Preflight/only.txt 1
rm Data/data.txt
mv main.h main.hpp
lore stage move main.h main.hpp
put main.cpp 4
commit "Preflight change"

lore branch list
lore history

# Stop the server cleanly so that /data is flushed
kill -TERM "$SERVER_PID"
wait "$SERVER_PID" || true
rm -rf "$WORK" /tmp/lore-global /tmp/lore-auth
