#!/usr/bin/env bash
# Copyright Epic Games, Inc. All Rights Reserved.
# Build-time sysroot inputs only. Never downloads, installs, or bundles libraries.
set -euo pipefail
out="${1:?Pass the UBT intermediate SDK directory}"
mkdir -p "$out/include" "$out/lib" "$out/protocols"
if ! command -v pkg-config >/dev/null || ! command -v wayland-scanner >/dev/null ||
	! pkg-config --exists 'wayland-client >= 1.20' 'wayland-protocols >= 1.31' wayland-egl wayland-cursor egl gl freetype2 xkbcommon; then
	echo "Install system development packages in the build Linux/WSL distro." >&2
	echo "Ubuntu: sudo apt install pkg-config libwayland-dev wayland-protocols libegl-dev libgl-dev libfreetype-dev libxkbcommon-dev" >&2
	echo "Windows builds use the default WSL distro, or UBA_VISUALIZER_WSL_DISTRO." >&2
	exit 1
fi
wayland_include="$(pkg-config --variable=includedir wayland-client)"
cp -u "$wayland_include"/wayland-*.h "$out/include/"
for entry in egl:EGL gl:GL egl:KHR freetype2:freetype2 xkbcommon:xkbcommon; do
	module="${entry%%:*}"
	directory="${entry#*:}"
	include="$(pkg-config --variable=includedir "$module")"
	# Copy only graphics headers, never the host's libc/C++ headers into UE's SDK.
	cp -ru "$include/$directory" "$out/include/"
done
for entry in wayland-client:wayland-client wayland-egl:wayland-egl wayland-cursor:wayland-cursor egl:EGL gl:GL freetype2:freetype xkbcommon:xkbcommon; do
	module="${entry%%:*}"
	library="${entry#*:}"
	libdir="$(pkg-config --variable=libdir "$module")"
	cp -uL "$libdir/lib$library.so" "$out/lib/lib$library.so"
done
protocols="$(pkg-config --variable=pkgdatadir wayland-protocols)"
for protocol in stable/xdg-shell/xdg-shell stable/viewporter/viewporter staging/fractional-scale/fractional-scale-v1; do
	name="${protocol##*/}"
	xml="$protocols/$protocol.xml"
	for mode in client-header private-code; do
		if [[ "$mode" == client-header ]]; then file="$out/protocols/$name-client-protocol.h"
		else file="$out/protocols/$name-protocol.inc"; fi
		wayland-scanner "$mode" "$xml" "$file.tmp"
		if cmp -s "$file.tmp" "$file"; then rm "$file.tmp"; else mv "$file.tmp" "$file"; fi
	done
done
printf 'Prepared Linux system graphics SDK: %s\n' "$out"
