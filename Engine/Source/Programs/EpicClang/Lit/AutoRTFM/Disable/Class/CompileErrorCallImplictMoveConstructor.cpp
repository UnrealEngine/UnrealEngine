// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM/Defines.h"

#include <utility>

class NonTrivial
{
public:
    NonTrivial(NonTrivial&&);
    ~NonTrivial();
};

class AUTORTFM_DISABLE Class
{
    NonTrivial NonTrivialMember;
};

void ClosedFunction(Class&& O)
{
    // CHECK: CompileErrorCallImplictMoveConstructor.cpp:[[# @LINE + 8]]:8: error: call to AutoRTFM-disabled move constructor 'Class' from AutoRTFM-enabled function 'ClosedFunction'
    // CHECK: CompileErrorCallImplictMoveConstructor.cpp:[[# @LINE - 8]]:24: note: declaration of AutoRTFM-disabled move constructor 'Class' here
    // CHECK: CompileErrorCallImplictMoveConstructor.cpp:[[# @LINE + 6]]:8: note: to fix, either:
    // CHECK: CompileErrorCallImplictMoveConstructor.cpp:[[# @LINE + 5]]:8: note: see Engine/Source/Runtime/AutoRTFM/Documentation/ModesAndAttributes.md for more information
    // CHECK: CompileErrorCallImplictMoveConstructor.cpp:[[# @LINE + 5]]:1: error: call to AutoRTFM-disabled destructor '~Class' from AutoRTFM-enabled function 'ClosedFunction'
    // CHECK: CompileErrorCallImplictMoveConstructor.cpp:[[# @LINE - 12]]:24: note: declaration of AutoRTFM-disabled destructor '~Class' here
    // CHECK: CompileErrorCallImplictMoveConstructor.cpp:[[# @LINE + 3]]:1: note: to fix, either:
    // CHECK: CompileErrorCallImplictMoveConstructor.cpp:[[# @LINE + 2]]:1: note: see Engine/Source/Runtime/AutoRTFM/Documentation/ModesAndAttributes.md for more information
	Class C{std::move(O)};
}
