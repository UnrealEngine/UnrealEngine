// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderSkippedBodies.h -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -skip-function-bodies -Xclang -emit-pch -o %t.x64.pch 2>&1 | FileCheck %s --allow-empty %filecheck_options
// RUN: clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -include-pch -Xclang %t.x64.pch -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s --allow-empty %filecheck_options
// RUN: clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -DINCLUDE_DIRECTLY -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s --allow-empty %filecheck_options
// RUN: clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderSkippedBodies.h -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -skip-function-bodies -Xclang -emit-pch -o %t.aarch64.pch 2>&1 | FileCheck %s --allow-empty %filecheck_options
// RUN: clang++ %s -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -include-pch -Xclang %t.aarch64.pch -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s --allow-empty %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c /TP %S/Inputs/PrecompiledHeaderSkippedBodies.h /O2 -Xclang -skip-function-bodies -Xclang -emit-pch -o %t.win.pch 2>&1 | FileCheck %s --allow-empty %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c %s /O2 -Xclang -include-pch -Xclang %t.win.pch -Xclang -emit-llvm /Fo%t.win.ll 2>&1 | FileCheck %s --allow-empty %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c %s /O2 /DINCLUDE_DIRECTLY -Xclang -emit-llvm /Fo%t.win.direct.ll 2>&1 | FileCheck %s --allow-empty %filecheck_options

// A parser told to skip function bodies keeps the ones mode resolution reads,
// so an AUTORTFM_INFER function still has a visible body and the missing-body
// diagnostic must not fire. Covers the function annotated on its own
// declaration and the one inheriting the annotation from an enclosing class
// template. The precompiled build and the direct include must agree, and both
// must be clean.

#ifdef INCLUDE_DIRECTLY
#include "Inputs/PrecompiledHeaderSkippedBodies.h"
#endif

struct FThing
{
};

extern "C" FThing* Use()
{
	InferredWithBody();
	TInferredHolder<FThing> Holder;
	return Holder.Get();
}

// CHECK-NOT: error
// CHECK-NOT: warning
