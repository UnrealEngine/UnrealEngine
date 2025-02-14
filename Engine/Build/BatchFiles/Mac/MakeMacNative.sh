#!/bin/sh
# Copyright Epic Games, Inc. All Rights Reserved.

IOSBinaryPath=$1
AppBundleName=$2

rm -rf "$IOSBinaryPath/MacNative"
mkdir -p "$IOSBinaryPath/MacNative/$AppBundleName/Wrapper"
ln -s "Wrapper/$AppBundleName" "$IOSBinaryPath/MacNative/$AppBundleName/WrappedBundle"
rsync -au "$IOSBinaryPath/$AppBundleName" "$IOSBinaryPath/MacNative/$AppBundleName/Wrapper"
