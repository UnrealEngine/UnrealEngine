// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderInferDefinedByConsumer.h -fautortfm -fno-exceptions %linux_x64_options -O2 -fpch-instantiate-templates -Xclang -emit-pch -o %t.x64.pch 2>&1 | FileCheck %s --allow-empty %filecheck_options
// RUN: clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -fpch-instantiate-templates -Xclang -include-pch -Xclang %t.x64.pch -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s --allow-empty %filecheck_options
// RUN: clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -DINCLUDE_DIRECTLY -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s --allow-empty %filecheck_options
// RUN: clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderInferDefinedByConsumer.h -fautortfm -fno-exceptions %linux_aarch64_options -O2 -fpch-instantiate-templates -Xclang -emit-pch -o %t.aarch64.pch 2>&1 | FileCheck %s --allow-empty %filecheck_options
// RUN: clang++ %s -fautortfm -fno-exceptions %linux_aarch64_options -O2 -fpch-instantiate-templates -Xclang -include-pch -Xclang %t.aarch64.pch -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s --allow-empty %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c /TP %S/Inputs/PrecompiledHeaderInferDefinedByConsumer.h /O2 -fpch-instantiate-templates -Xclang -emit-pch -o %t.win.pch 2>&1 | FileCheck %s --allow-empty %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c %s /O2 -fpch-instantiate-templates -Xclang -include-pch -Xclang %t.win.pch -Xclang -emit-llvm /Fo%t.win.ll 2>&1 | FileCheck %s --allow-empty %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c %s /O2 /DINCLUDE_DIRECTLY -Xclang -emit-llvm /Fo%t.win.direct.ll 2>&1 | FileCheck %s --allow-empty %filecheck_options

// Declaring AUTORTFM_INFER in a header and defining it in the .cpp is ordinary
// and correct, and must compile cleanly whether or not the header is
// precompiled.
//
// Building the precompiled header has not read this file yet, so it cannot
// conclude that the bodies below are missing. -fpch-instantiate-templates is
// used throughout because UnrealBuildTool passes it on every Clang
// precompiled-header build.

#ifdef INCLUDE_DIRECTLY
#include "Inputs/PrecompiledHeaderInferDefinedByConsumer.h"
#endif

// The bodies the header declared and could not see.
AUTORTFM_INFER void DefinedByConsumer()
{
	AnExternalFunction();
}

AUTORTFM_INFER void FThing::Method()
{
	AnExternalFunction();
}

extern "C" void Use()
{
	CallsBoth();
}

// CHECK-NOT: error
// CHECK-NOT: warning
