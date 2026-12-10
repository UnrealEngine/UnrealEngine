// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM/Defines.h"

class Class
{
public:
    AUTORTFM_DISABLE ~Class();
};

void ClosedFunction()
{
    // CHECK: CompileErrorCallDestructor.cpp:[[# @LINE + 5]]:1: error: call to AutoRTFM-disabled destructor '~Class' from AutoRTFM-enabled function 'ClosedFunction'
    // CHECK: CompileErrorCallDestructor.cpp:[[# @LINE - 6]]:22: note: declaration of AutoRTFM-disabled destructor '~Class' here
    // CHECK: CompileErrorCallDestructor.cpp:[[# @LINE + 3]]:1: note: to fix, either:
    // CHECK: CompileErrorCallDestructor.cpp:[[# @LINE + 2]]:1: note: see Engine/Source/Runtime/AutoRTFM/Documentation/ModesAndAttributes.md for more information
	Class C;
}
