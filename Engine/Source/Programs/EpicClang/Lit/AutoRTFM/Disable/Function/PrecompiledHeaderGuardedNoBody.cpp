// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN:     clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderGuardedNoBody.h -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -emit-pch -o %t.x64.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -include-pch -Xclang %t.x64.pch -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -DINCLUDE_DIRECTLY -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options
// RUN:     clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderGuardedNoBody.h -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -emit-pch -o %t.aarch64.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -include-pch -Xclang %t.aarch64.pch -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options
// RUN:     clang-cl %windows_options -fautortfm /c /TP %S/Inputs/PrecompiledHeaderGuardedNoBody.h /O2 -Xclang -emit-pch -o %t.win.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm /c %s /O2 -Xclang -include-pch -Xclang %t.win.pch -Xclang -emit-llvm /Fo%t.win.ll 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm /c %s /O2 /DINCLUDE_DIRECTLY -Xclang -emit-llvm /Fo%t.win.direct.ll 2>&1 | FileCheck %s %filecheck_options

// Precompiling a header must not change which diagnostics it produces.
//
// The header calls NeverDefined(), which is AUTORTFM_INFER and defined nowhere,
// from behind a guard. The guard settles the caller's own mode but says nothing
// about whether the callee has a body, so the missing body must still be
// reported. The last two RUN lines of each pair compile the same header via a
// precompiled header and by including it directly, and the two must agree.

#ifdef INCLUDE_DIRECTLY
#include "Inputs/PrecompiledHeaderGuardedNoBody.h"
#endif

extern "C" void Use()
{
	GuardedCaller();
}

// Building the precompiled header cannot tell a body that will never exist
// from one it has simply not read yet, so it says nothing.
// PREFIX-NOT: error
// PREFIX-NOT: warning

// CHECK:      error:{{.*}}function 'NeverDefined' annotated with autortfm(infer) must have a visible body
// CHECK:      1 error generated.
