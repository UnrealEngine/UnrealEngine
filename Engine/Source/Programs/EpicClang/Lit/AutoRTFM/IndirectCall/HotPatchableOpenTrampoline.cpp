// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O2 /Fo%t_winO2.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO2.ll

// When the address of a hot-patchable open-mode function is taken,
// EmitModeTrampolinesForAddressTakes routes the address-take through an
// enable-mode trampoline. The trampoline becomes the entry point reached
// through the function pointer, so it must inherit the hot-patch padding of
// the original function to stay patchable by the instrumentation runtime.
//
// patchable_function_entry(14, 12) mirrors the engine's
// INSTRUMENTATION_FUNCTION_HOTPATCHABLE macro (14 total NOPs, 12 of them
// before the entry). Clang lowers it to "patchable-function-entry"="2"
// (14 - 12 NOPs after the entry) and "patchable-function-prefix"="12".

#include "AutoRTFM.h"

using Fn = void (*)(int*);

extern "C" __attribute__((patchable_function_entry(14, 12)))
AUTORTFM_OPEN void HotPatchableOpen(int* P)
{
	*P = 42;
}

// A global function pointer keeps the trampoline's address live so its
// definition, and therefore its attributes, survive optimization.
Fn GHotPatchablePtr = &HotPatchableOpen;

// The synthesized trampoline carries the same hot-patch padding as the
// original function.
// CHECK: define {{.*}} @__RTFM.ModeTrampoline.HotPatchableOpen({{.*}}) #[[ATTR:[0-9]+]]
// CHECK: attributes #[[ATTR]] = {{.*}}"patchable-function-entry"="2"{{.*}}"patchable-function-prefix"="12"
