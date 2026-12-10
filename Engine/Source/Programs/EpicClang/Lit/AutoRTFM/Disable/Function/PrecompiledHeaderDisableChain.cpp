// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN:     clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderDisableChain.h -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -emit-pch -o %t.x64.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -include-pch -Xclang %t.x64.pch -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -DINCLUDE_DIRECTLY -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options
// RUN:     clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderDisableChain.h -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -emit-pch -o %t.aarch64.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -include-pch -Xclang %t.aarch64.pch -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options
// RUN:     clang-cl %windows_options -fautortfm /c /TP %S/Inputs/PrecompiledHeaderDisableChain.h /O2 -Xclang -emit-pch -o %t.win.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm /c %s /O2 -Xclang -include-pch -Xclang %t.win.pch -Xclang -emit-llvm /Fo%t.win.ll 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm /c %s /O2 /DINCLUDE_DIRECTLY -Xclang -emit-llvm /Fo%t.win.direct.ll 2>&1 | FileCheck %s %filecheck_options

// A precompiled header must not shorten the chain of notes that explains why a
// call is a violation.
//
// Middle() is AUTORTFM_INFER and resolves to disable because of its unguarded
// call to Disabled(). The precompiled header settles that and carries the answer
// across, so the consumer never rebuilds Middle()'s call graph and has no reason
// of its own to walk. It must still name Disabled() as the cause rather than
// stopping at Middle(), whose own declaration says AUTORTFM_INFER and not
// AUTORTFM_DISABLE. That is what AutoRTFMInferredDisableReason carries.
//
// The third RUN line of each pair includes the header directly, where the reason
// is derived locally, and the two paths must produce the same diagnostic.

#ifdef INCLUDE_DIRECTLY
#include "Inputs/PrecompiledHeaderDisableChain.h"
#endif

extern "C" void Use()
{
	Middle();
}

// Resolving Middle() to disable is not itself a violation, so building the
// precompiled header reports nothing.
// PREFIX-NOT: error
// PREFIX-NOT: warning

// CHECK:      error:{{.*}}call to AutoRTFM-disabled function 'Middle' from AutoRTFM-enabled function 'Use'
// CHECK:      note:{{.*}}via AutoRTFM-inferred function 'Middle'
// CHECK:      note:{{.*}}declaration of AutoRTFM-disabled function 'Disabled' here
// The note that names the attribute has to name the one that actually disabled
// something. Reporting Middle() as the root would print AUTORTFM_INFER here.
// CHECK:      note:{{.*}}AUTORTFM_DISABLE declared here
// CHECK:      1 error generated.
