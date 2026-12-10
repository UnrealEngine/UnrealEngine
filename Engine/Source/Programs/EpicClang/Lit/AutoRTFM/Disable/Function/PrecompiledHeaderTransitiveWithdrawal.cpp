// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN:     clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderTransitiveWithdrawal.h -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -emit-pch -o %t.x64.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -include-pch -Xclang %t.x64.pch -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -DINCLUDE_DIRECTLY -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options
// RUN:     clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderTransitiveWithdrawal.h -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -emit-pch -o %t.aarch64.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -include-pch -Xclang %t.aarch64.pch -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options
// RUN:     clang-cl %windows_options -fautortfm /c /TP %S/Inputs/PrecompiledHeaderTransitiveWithdrawal.h /O2 -Xclang -emit-pch -o %t.win.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm /c %s /O2 -Xclang -include-pch -Xclang %t.win.pch -Xclang -emit-llvm /Fo%t.win.ll 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm /c %s /O2 /DINCLUDE_DIRECTLY -Xclang -emit-llvm /Fo%t.win.direct.ll 2>&1 | FileCheck %s %filecheck_options

// The validated mark is withdrawn transitively, not just from the function that
// fails to earn it.
//
// A consumer skips a marked body outright rather than walking through it, so the
// walk that reaches an unsettled body has to pass through everything above it.
// The header's chain is Outer -> Inner -> Middle -> Undecided, and the only
// function the consumer names is Outer. Every step below Outer is reached by
// walking through it, so if Outer keeps the mark on the strength of its own edges
// the walk stops there and the violation in Inner is reported by nobody.
//
// The third RUN line of each pair includes the header directly, and the two paths
// must produce the same diagnostic.

#ifdef INCLUDE_DIRECTLY
#include "Inputs/PrecompiledHeaderTransitiveWithdrawal.h"
#endif

// The definition the header lacked. Its unguarded call to a disabled function
// makes it disabled, which propagates to Middle and turns Inner's call into a
// violation.
AUTORTFM_INFER void Undecided()
{
	Disabled();
}

extern "C" void Use()
{
	Outer();
}

// Every verdict the header invites depends on the definition above, so building
// the precompiled header reports nothing.
// PREFIX-NOT: error
// PREFIX-NOT: warning

// CHECK:      error:{{.*}}call to AutoRTFM-disabled function 'Middle' from AutoRTFM-enabled function 'Inner'
// CHECK:      note:{{.*}}via AutoRTFM-inferred function 'Middle'
// CHECK:      note:{{.*}}via AutoRTFM-inferred function 'Undecided'
// CHECK:      note:{{.*}}declaration of AutoRTFM-disabled function 'Disabled' here

// Outer calls only Inner, which stays enabled, and Middle and Undecided are both
// disabled and so exempt, so this is the only error.
// CHECK:      1 error generated.
