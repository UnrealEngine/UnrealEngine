// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN:     clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderChainedFirst.h -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -emit-pch -o %t.x64.first.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN:     clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderChainedSecond.h -fautortfm -fno-exceptions %linux_x64_options -O2 -I %S/Inputs -Xclang -include-pch -Xclang %t.x64.first.pch -Xclang -emit-pch -o %t.x64.second.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -include-pch -Xclang %t.x64.second.pch -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -I %S/Inputs -DINCLUDE_DIRECTLY -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options
// RUN:     clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderChainedFirst.h -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -emit-pch -o %t.aarch64.first.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN:     clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderChainedSecond.h -fautortfm -fno-exceptions %linux_aarch64_options -O2 -I %S/Inputs -Xclang -include-pch -Xclang %t.aarch64.first.pch -Xclang -emit-pch -o %t.aarch64.second.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -include-pch -Xclang %t.aarch64.second.pch -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options

// A mode settled in one AST file is readable by the next one in the chain, and
// the chain of notes still reaches the root two files down.
//
// The first precompiled header settles First() to disable and records Disabled()
// as the reason. The second is compiled against it and settles Second() to
// disable, reading First()'s mode rather than rederiving it, and recording
// First() as its own reason. Neither resolution is a violation, so both builds are
// silent. The translation unit then calls Second() from enabled code, and the
// diagnostic has to walk Second -> First -> Disabled across all three
// compilations.
//
// The last RUN line of the x64 pair includes both headers directly, where every
// reason is derived locally, and the two paths must produce the same diagnostic.

#ifdef INCLUDE_DIRECTLY
#include "PrecompiledHeaderChainedSecond.h"
#endif

extern "C" void Use()
{
	Second();
}

// PREFIX-NOT: error
// PREFIX-NOT: warning

// CHECK:      error:{{.*}}call to AutoRTFM-disabled function 'Second' from AutoRTFM-enabled function 'Use'
// CHECK:      note:{{.*}}via AutoRTFM-inferred function 'Second'
// CHECK:      note:{{.*}}via AutoRTFM-inferred function 'First'
// CHECK:      note:{{.*}}declaration of AutoRTFM-disabled function 'Disabled' here
// CHECK:      1 error generated.
