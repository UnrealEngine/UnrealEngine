// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -g -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -g -o - %s 2>&1 | FileCheck %s %filecheck_options

// CHECK: [[# @LINE + 1]]:3: error: {{\[\[}}clang::autortfm]] attribute mode has invalid value: -1
[[clang::autortfm(-1)]] int NegativeMode()
{
	return 0;
}

// CHECK: [[# @LINE + 1]]:3: error: {{\[\[}}clang::autortfm]] attribute mode has invalid value: 99
[[clang::autortfm(99)]] int LargeMode()
{
	return 0;
}
