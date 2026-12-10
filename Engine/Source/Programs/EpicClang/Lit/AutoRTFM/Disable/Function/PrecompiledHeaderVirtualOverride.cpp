// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN:     clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderVirtualOverride.h -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -emit-pch -o %t.x64.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -include-pch -Xclang %t.x64.pch -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -DINCLUDE_DIRECTLY -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options
// RUN:     clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderVirtualOverride.h -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -emit-pch -o %t.aarch64.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -include-pch -Xclang %t.aarch64.pch -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options
// RUN:     clang-cl %windows_options -fautortfm /c /TP %S/Inputs/PrecompiledHeaderVirtualOverride.h /O2 -Xclang -emit-pch -o %t.win.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm /c %s /O2 -Xclang -include-pch -Xclang %t.win.pch -Xclang -emit-llvm /Fo%t.win.ll 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm /c %s /O2 /DINCLUDE_DIRECTLY -Xclang -emit-llvm /Fo%t.win.direct.ll 2>&1 | FileCheck %s %filecheck_options

// A body whose overridden base is undecided must not be marked as validated,
// because its verdict is not this compilation's to give.
//
// FDerived::Act is AUTORTFM_DISABLE, and every input the disabled-call and
// caller-must-be-enabled validators read about it is settled while the
// precompiled header is built: its own mode is declared, and its body calls
// nothing. Only the override-mode validator wants more, namely FBase::Act's
// mode, which is AUTORTFM_INFER with no body there and so undecided. Marking
// FDerived::Act on the strength of the other two would mean the consumer skipped
// the body outright and the conflict below went unreported by everyone.
//
// The third RUN line of each pair includes the header directly, and the two
// paths must produce the same diagnostic.

#ifdef INCLUDE_DIRECTLY
#include "Inputs/PrecompiledHeaderVirtualOverride.h"
#endif

// The body the header lacked. It reaches nothing disabled, so it resolves to
// enable, which is the one base mode a disabled override cannot be paired with.
AUTORTFM_INFER void FBase::Act()
{
}

// Disabled, so this call is not itself a violation. It exists to put
// FDerived::Act into the consumer's call graph, which is where the override-mode
// validator looks for it.
extern "C" AUTORTFM_DISABLE void Use()
{
	FDerived D;
	D.Act();
}

// The base is undecided while the precompiled header is built, and the validator
// passes over an undecided base rather than guessing at it.
// PREFIX-NOT: error
// PREFIX-NOT: warning

// CHECK:      error:{{.*}}'Act' has AutoRTFM mode AUTORTFM_DISABLE but overrides {{.*}}which has mode AUTORTFM_ENABLE
// CHECK:      note:{{.*}}overridden function 'Act' declared here with mode AUTORTFM_ENABLE
// CHECK:      1 error generated.
