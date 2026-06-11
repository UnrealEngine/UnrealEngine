// Copyright Epic Games, Inc. All Rights Reserved.

// RUN: clang++ -std=c++17 -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -o - %s

static_assert(__epic_clang__ == 1);
static_assert(__AUTORTFM__ == 1);
