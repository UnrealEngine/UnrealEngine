// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN:     clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderGuardedNoBody.h -fautortfm -fno-exceptions %linux_x64_options -O2 -fpch-instantiate-templates -Xclang -emit-pch -o %t.x64.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -fpch-instantiate-templates -Xclang -include-pch -Xclang %t.x64.pch -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options
// RUN:     clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderGuardedNoBody.h -fautortfm -fno-exceptions %linux_aarch64_options -O2 -fpch-instantiate-templates -Xclang -emit-pch -o %t.aarch64.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_aarch64_options -O2 -fpch-instantiate-templates -Xclang -include-pch -Xclang %t.aarch64.pch -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options
// RUN:     clang-cl %windows_options -fautortfm /c /TP %S/Inputs/PrecompiledHeaderGuardedNoBody.h /O2 -fpch-instantiate-templates -Xclang -emit-pch -o %t.win.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm /c %s /O2 -fpch-instantiate-templates -Xclang -include-pch -Xclang %t.win.pch -Xclang -emit-llvm /Fo%t.win.ll 2>&1 | FileCheck %s %filecheck_options

// The same as PrecompiledHeaderGuardedNoBody.cpp but built with
// -fpch-instantiate-templates, which UnrealBuildTool passes on every Clang
// precompiled-header build, so this is the configuration the engine compiles
// in. It must not change where the missing-body diagnostic is reported:
// building the precompiled header stays silent, and the translation unit that
// includes it reports the violation.

extern "C" void Use()
{
	GuardedCaller();
}

// PREFIX-NOT: error
// PREFIX-NOT: warning

// CHECK:      error:{{.*}}function 'NeverDefined' annotated with autortfm(infer) must have a visible body
// CHECK:      1 error generated.
