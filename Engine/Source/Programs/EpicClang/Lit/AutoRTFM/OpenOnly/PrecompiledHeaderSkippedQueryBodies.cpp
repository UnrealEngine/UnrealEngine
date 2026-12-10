// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderSkippedQueryBodies.h -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -skip-function-bodies -Xclang -emit-pch -o %t.x64.pch 2>&1 | FileCheck %s --allow-empty %filecheck_options
// RUN: clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -include-pch -Xclang %t.x64.pch -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s --allow-empty %filecheck_options
// RUN: clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -DINCLUDE_DIRECTLY -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s --allow-empty %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c /TP %S/Inputs/PrecompiledHeaderSkippedQueryBodies.h /O2 -Xclang -skip-function-bodies -Xclang -emit-pch -o %t.win.pch 2>&1 | FileCheck %s --allow-empty %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c %s /O2 -Xclang -include-pch -Xclang %t.win.pch -Xclang -emit-llvm /Fo%t.win.ll 2>&1 | FileCheck %s --allow-empty %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c %s /O2 /DINCLUDE_DIRECTLY -Xclang -emit-llvm /Fo%t.win.direct.ll 2>&1 | FileCheck %s --allow-empty %filecheck_options

// The guard recognizer reads the body of an autortfm_inlined_query wrapper to
// learn what it queries, so a parser told to skip function bodies must keep
// those bodies even when the wrapper's mode is already decided. Otherwise a
// guard written with AutoRTFM::IsClosed() or AutoRTFM::UnreachableIfClosed()
// goes unrecognized wherever the header came from a precompiled header with
// skipped bodies, which is how Clangd builds its preamble.

#ifdef INCLUDE_DIRECTLY
#include "Inputs/PrecompiledHeaderSkippedQueryBodies.h"
#endif

void EarlyReturn()
{
	if (AutoRTFM::IsClosed())
	{
		return;
	}
	Disabled();
}

void Trap()
{
	AutoRTFM::UnreachableIfClosed();
	Disabled();
}

// CHECK-NOT: error
// CHECK-NOT: warning
