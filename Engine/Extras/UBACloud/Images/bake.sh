#!/bin/bash
# UBA Cloud helper image (UBA-3): run ON A BUILDER VM (Ubuntu 24.04 LTS, x86_64) that `RunUBT.bat -Mode=UbaCloud -Setup`
# starts from Canonical's public image and stops after this script. It installs WineHQ stable (pinned), the engine's own
# UBA binaries (the Windows UbaAgent.exe and UbaWine.dll.so, from Engine/Binaries/Win64/UnrealBuildAccelerator/x64 of the
# engine that bakes the image: helper and host UBA versions must match), and /opt/uba/start-agent.sh, which the
# per-session user data calls. Setup then creates the machine image and tags it uba-version=<UBA version>.
#
#   bake.sh <url of uba-binaries.tar.gz> <sha256 of it> [wine version]
#
# The archive URL is a short-lived presigned URL to the private bucket setup created; it holds no credentials of the user.
# Nothing here writes a cloud credential: helpers carry none (no instance profile).
set -euo pipefail

UBA_URL="${1:?usage: bake.sh <uba-binaries url> <sha256> [wine version]}"
UBA_SHA256="${2:?sha256 of the archive}"
WINE_VERSION="${3:-10.0.0.0~noble-1}"   # WineHQ stable, pinned; Epic's helpers use Wine 11 (minimum unverified)

export DEBIAN_FRONTEND=noninteractive
dpkg --add-architecture i386
apt-get update
apt-get install --yes --no-install-recommends ca-certificates curl gnupg xvfb
install -d -m 0755 /etc/apt/keyrings
curl -fsSL https://dl.winehq.org/wine-builds/winehq.key -o /etc/apt/keyrings/winehq-archive.key
curl -fsSL https://dl.winehq.org/wine-builds/ubuntu/dists/noble/winehq-noble.sources -o /etc/apt/sources.list.d/winehq-noble.sources
apt-get update
apt-get install --yes --install-recommends "winehq-stable=${WINE_VERSION}" "wine-stable=${WINE_VERSION}" \
	"wine-stable-amd64=${WINE_VERSION}" "wine-stable-i386=${WINE_VERSION}"
apt-mark hold winehq-stable wine-stable wine-stable-amd64 wine-stable-i386

useradd --system --create-home --home-dir /var/lib/uba --shell /usr/sbin/nologin uba || true
install -d -o uba -g uba -m 0750 /opt/uba /var/lib/uba/store
curl -fsSL "$UBA_URL" -o /tmp/uba.tar.gz
echo "${UBA_SHA256}  /tmp/uba.tar.gz" | sha256sum -c -
tar -xzf /tmp/uba.tar.gz -C /opt/uba
rm -f /tmp/uba.tar.gz
test -f /opt/uba/UbaAgent.exe && test -f /opt/uba/UbaWine.dll.so

# A Wine prefix for the service user, created once at bake time (first start is otherwise slow).
sudo -u uba env WINEPREFIX=/var/lib/uba/prefix WINEDEBUG=-all wineboot --init
sudo -u uba env WINEPREFIX=/var/lib/uba/prefix WINEDEBUG=-all wineserver --wait

install -m 0755 "$(dirname "$0")/start-agent.sh" /opt/uba/start-agent.sh
cat /opt/uba/VERSION 2>/dev/null || true
apt-get clean
rm -rf /var/lib/apt/lists/*
echo "bake: done"
