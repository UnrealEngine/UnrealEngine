// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM/Defines.h"

class Class
{
public:
    AUTORTFM_DISABLE void NonStatic();
};

void ClosedFunction()
{
    // CHECK: CompileErrorCallNonStatic.cpp:[[# @LINE + 4]]:2: error: call to AutoRTFM-disabled function 'NonStatic' from AutoRTFM-enabled function 'ClosedFunction'
    // CHECK: CompileErrorCallNonStatic.cpp:[[# @LINE - 6]]:27: note: declaration of AutoRTFM-disabled function 'NonStatic' here
    // CHECK: CompileErrorCallNonStatic.cpp:[[# @LINE + 2]]:2: note: to fix, either:
    // CHECK: CompileErrorCallNonStatic.cpp:[[# @LINE + 1]]:2: note: see Engine/Source/Runtime/AutoRTFM/Documentation/ModesAndAttributes.md for more information
	Class{}.NonStatic();
}
