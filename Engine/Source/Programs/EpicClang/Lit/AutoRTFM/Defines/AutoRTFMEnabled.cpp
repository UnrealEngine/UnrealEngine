// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -std=c++17 -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -o - %s

static_assert(__epic_clang__ == 1);
static_assert(__AUTORTFM__ == 1);
