// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN:     clang++ -c -x c++-header %S/Inputs/SkippedBodiesReadByInference.h -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -skip-function-bodies -Xclang -emit-pch -o %t.x64.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -include-pch -Xclang %t.x64.pch -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -DINCLUDE_DIRECTLY -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options
// RUN:     clang++ -c -x c++-header %S/Inputs/SkippedBodiesReadByInference.h -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -skip-function-bodies -Xclang -emit-pch -o %t.aarch64.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang++ %s -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -include-pch -Xclang %t.aarch64.pch -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s %filecheck_options
// RUN:     clang-cl %windows_options -fautortfm /c /TP %S/Inputs/SkippedBodiesReadByInference.h /O2 -Xclang -skip-function-bodies -Xclang -emit-pch -o %t.win.pch 2>&1 | FileCheck %s --check-prefix=PREFIX --allow-empty %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm /c %s /O2 -Xclang -include-pch -Xclang %t.win.pch -Xclang -emit-llvm /Fo%t.win.ll 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm /c %s /O2 /DINCLUDE_DIRECTLY -Xclang -emit-llvm /Fo%t.win.direct.ll 2>&1 | FileCheck %s %filecheck_options

// A parser told to skip function bodies still parses the ones mode resolution
// reads, so skipping changes no mode. Both functions the header defines reach a
// disabled callee, so both resolve to disable and the enabled callers below are
// errors. The precompiled build and the direct include must agree.

#ifdef INCLUDE_DIRECTLY
#include "Inputs/SkippedBodiesReadByInference.h"
#endif

void CallsViaTemplate()
{
	ReachesViaTemplate();
}

void CallsDirectly()
{
	ReachesDirectly();
}

// The header calls nothing from an enabled function, so there is nothing for
// the precompiled header build to report.
// PREFIX-NOT: error
// PREFIX-NOT: warning

// CHECK-DAG: error:{{.*}}call to AutoRTFM-disabled function 'ReachesViaTemplate' from AutoRTFM-enabled function 'CallsViaTemplate'
// CHECK-DAG: error:{{.*}}call to AutoRTFM-disabled function 'ReachesDirectly' from AutoRTFM-enabled function 'CallsDirectly'
