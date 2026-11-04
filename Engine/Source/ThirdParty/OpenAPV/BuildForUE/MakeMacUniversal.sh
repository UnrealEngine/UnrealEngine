#!/bin/sh
# Copyright Epic Games, Inc. All Rights Reserved.

# Combines the per-architecture Mac builds of liboapv.a into one universal library and prints what it contains.
# Usage: MakeMacUniversal.sh <BuildCMakeLib lib root> <output dir>

set -e
LIB_ROOT="$1"
OUTPUT_DIR="$2"

mkdir -p "$OUTPUT_DIR"
for ARCH in arm64 x86_64; do
	LIB=`find "$LIB_ROOT/$ARCH" -name liboapv.a | head -1`
	if [ -z "$LIB" ]; then
		echo "No liboapv.a under $LIB_ROOT/$ARCH"
		exit 1
	fi
	echo "$ARCH: $LIB"
	mkdir -p "$OUTPUT_DIR/$ARCH"
	cp "$LIB" "$OUTPUT_DIR/$ARCH/"
done

lipo -create "$OUTPUT_DIR/arm64/liboapv.a" "$OUTPUT_DIR/x86_64/liboapv.a" -output "$OUTPUT_DIR/liboapv.a"
lipo -info "$OUTPUT_DIR/liboapv.a"
echo "Minimum macOS per object:"
otool -l "$OUTPUT_DIR/liboapv.a" | grep minos | sort | uniq -c
for ARCH in arm64 x86_64; do
	echo "$ARCH oapv functions: `nm -gU -arch $ARCH "$OUTPUT_DIR/liboapv.a" | grep -c ' T _oapv'`"
done
