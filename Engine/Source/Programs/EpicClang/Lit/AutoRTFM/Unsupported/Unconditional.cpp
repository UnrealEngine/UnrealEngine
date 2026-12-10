// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: not clang++ -fautortfm -mllvm -autortfm-error-on-unsupported -fno-exceptions %linux_x64_options     -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -mllvm -autortfm-error-on-unsupported -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -mllvm -autortfm-error-on-unsupported -fno-exceptions %linux_x64_options     -S -emit-llvm -O1 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -mllvm -autortfm-error-on-unsupported -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -mllvm -autortfm-error-on-unsupported -fno-exceptions %linux_x64_options     -S -emit-llvm -O2 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -mllvm -autortfm-error-on-unsupported -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -mllvm -autortfm-error-on-unsupported -fno-exceptions %linux_x64_options     -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -mllvm -autortfm-error-on-unsupported -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options

// CHECK: error: AutoRTFM cannot handle instruction call (unsupported inline assembly)
#define UNSUPPORTED_IN_CLOSED() __asm__ __volatile__("mov x8, x9\n")

extern "C" void F()
{
	UNSUPPORTED_IN_CLOSED();
}
