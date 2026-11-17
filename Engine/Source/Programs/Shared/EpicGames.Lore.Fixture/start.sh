#!/bin/bash

# Builds and runs the Lore fixture server. Usage: start.sh [-d]
#   -d   run detached in the background as container "lore-fixture"
# Test URL: EPICGAMES_LORE_FIXTURE_SERVER_URL=lore://127.0.0.1:41337

set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
TAG=lore-fixture
NAME=lore-fixture
DOCKER="${DOCKER_EXECUTABLE:-docker}"

# The Linux CLI that building LoreDriver copies to its output. LORE_CLI overrides it.
if [ -z "${LORE_CLI:-}" ]; then
	for candidate in $(ls -t "$DIR"/../../Horde/Drivers/LoreDriver/bin/*/*/Tools/linux-x64/lore 2>/dev/null); do
		LORE_CLI="$candidate"
		break
	done
fi
SERVER_IMAGE="$(sed -n 's/^ARG LORE_SERVER_IMAGE=//p' "$DIR/Dockerfile")"

if [ -z "${LORE_CLI:-}" ] || [ ! -f "$LORE_CLI" ]; then
	echo "Linux lore CLI not found. Build LoreDriver, or set LORE_CLI to a Linux lore binary." >&2
	exit 1
fi

# The CLI lives outside the build context, so build from a temporary context (never committed)
CONTEXT="$(mktemp -d)"
trap 'rm -rf "$CONTEXT"' EXIT
cp "$DIR/Dockerfile" "$DIR/setup.sh" "$DIR/entrypoint.sh" "$CONTEXT/"
cp "$LORE_CLI" "$CONTEXT/lore"
chmod +x "$CONTEXT/lore"

# The server image is public. Stale registry credentials make a pull fail with "denied", so pull anonymously.
if ! "$DOCKER" image inspect "$SERVER_IMAGE" > /dev/null 2>&1; then
	ANON="$(mktemp -d)"
	echo '{}' > "$ANON/config.json"
	"$DOCKER" --config "$ANON" pull "$SERVER_IMAGE"
	rm -rf "$ANON"
fi

"$DOCKER" build --tag "$TAG" "$CONTEXT"

"$DOCKER" rm -f "$NAME" > /dev/null 2>&1 || true
RUN_ARGS=(--name "$NAME" --publish 41337:41337/tcp --publish 41337:41337/udp --publish 41339:41339)
if [ "${1:-}" = "-d" ]; then
	"$DOCKER" run -d "${RUN_ARGS[@]}" "$TAG"
else
	"$DOCKER" run -it --rm "${RUN_ARGS[@]}" "$TAG"
fi
