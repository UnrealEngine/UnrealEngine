#!/bin/sh
# Copyright Epic Games, Inc. All Rights Reserved.
set -eu

SOURCE_ROOT=$TMPDIR/MLModelParser

SCRIPT_DIR=$(cd "$(dirname "$0")"; pwd -P)
ENGINE_ROOT=$SCRIPT_DIR/../../../../../../..
BIN_PATH=$SCRIPT_DIR/../../../../Binaries/ThirdParty/CoreMLModelFormat

if [ -d "$SOURCE_ROOT" ]; then rm -rf "$SOURCE_ROOT"; fi
mkdir -p "$TMPDIR"
tar -xf "$SCRIPT_DIR/../MLModelParser.zip" -C "$TMPDIR"
git -C "$SOURCE_ROOT" submodule update --init --recursive

"$ENGINE_ROOT/Build/BatchFiles/RunUAT.command" BuildCMakeLib \
	-TargetPlatform=Mac -TargetArchitecture="arm64;x86_64" -TargetConfigs=Release \
	-TargetLib=MLModelParser -TargetLibVersion=. \
	-TargetRootDir="$SOURCE_ROOT" -TargetLibSourcePath="$SOURCE_ROOT" \
	-BinOutputPath=bin \
	-CMakeGenerator=Xcode \
	-CMakeAdditionalArguments="-DCMAKE_OSX_DEPLOYMENT_TARGET=14.0 -DCMAKE_CROSSCOMPILING=FALSE" \
	-SkipCreateChangelist

mkdir -p "$BIN_PATH/Mac"
cp -f "$SOURCE_ROOT/bin/Mac/Release/libMLModelParser.dylib" "$BIN_PATH/Mac/"

rm -rf "$SOURCE_ROOT"
