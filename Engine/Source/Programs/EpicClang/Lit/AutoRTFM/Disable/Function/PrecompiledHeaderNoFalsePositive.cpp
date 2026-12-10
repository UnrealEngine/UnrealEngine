// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderClean.h -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -emit-pch -o %t.x64.pch 2>&1 | FileCheck %s --allow-empty %filecheck_options
// RUN: clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -include-pch -Xclang %t.x64.pch -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s --allow-empty %filecheck_options
// RUN: clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderClean.h -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -emit-pch -o %t.aarch64.pch 2>&1 | FileCheck %s --allow-empty %filecheck_options
// RUN: clang++ %s -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -include-pch -Xclang %t.aarch64.pch -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s --allow-empty %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c /TP %S/Inputs/PrecompiledHeaderClean.h /O2 -Xclang -emit-pch -o %t.win.pch 2>&1 | FileCheck %s --allow-empty %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c %s /O2 -Xclang -include-pch -Xclang %t.win.pch -Xclang -emit-llvm /Fo%t.win.ll 2>&1 | FileCheck %s --allow-empty %filecheck_options

// A header of entirely legitimate code stays silent, both when the precompiled
// header is built and when a translation unit includes it. The header covers
// enabled calling enabled, enabled calling disabled behind a guard, and both
// outcomes of AUTORTFM_INFER.

extern "C" void Use()
{
	CallsEnabled();
	CallsDisabledGuarded();
	InfersToEnable();
}

// CHECK-NOT: error
// CHECK-NOT: warning
