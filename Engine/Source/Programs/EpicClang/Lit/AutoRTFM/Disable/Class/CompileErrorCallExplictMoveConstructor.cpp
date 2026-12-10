// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM/Defines.h"

#include <utility>

class AUTORTFM_DISABLE Class
{
public:
    Class(Class&&);
};

void ClosedFunction(Class&& O)
{
    // CHECK: CompileErrorCallExplictMoveConstructor.cpp:[[# @LINE + 4]]:8: error: call to AutoRTFM-disabled move constructor 'Class' from AutoRTFM-enabled function 'ClosedFunction'
    // CHECK: CompileErrorCallExplictMoveConstructor.cpp:[[# @LINE - 6]]:5: note: declaration of AutoRTFM-disabled move constructor 'Class' here
    // CHECK: CompileErrorCallExplictMoveConstructor.cpp:[[# @LINE + 2]]:8: note: to fix, either:
    // CHECK: CompileErrorCallExplictMoveConstructor.cpp:[[# @LINE + 1]]:8: note: see Engine/Source/Runtime/AutoRTFM/Documentation/ModesAndAttributes.md for more information
	Class C{std::move(O)};
}
