// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM/Defines.h"

extern "C" void AnExternalFunction();

extern "C" AUTORTFM_DISABLE [[clang::noinline]] void NoInline()
{
	AnExternalFunction();
}

extern "C" void CallNoInline()
{
    // CHECK: CompileErrorCallNoInline.cpp:[[# @LINE + 4]]:2: error: call to AutoRTFM-disabled function 'NoInline' from AutoRTFM-enabled function 'CallNoInline'
    // CHECK: CompileErrorCallNoInline.cpp:[[# @LINE - 8]]:54: note: declaration of AutoRTFM-disabled function 'NoInline' here
    // CHECK: CompileErrorCallNoInline.cpp:[[# @LINE + 2]]:2: note: to fix, either:
    // CHECK: CompileErrorCallNoInline.cpp:[[# @LINE + 1]]:2: note: see Engine/Source/Runtime/AutoRTFM/Documentation/ModesAndAttributes.md for more information
	NoInline();
}
