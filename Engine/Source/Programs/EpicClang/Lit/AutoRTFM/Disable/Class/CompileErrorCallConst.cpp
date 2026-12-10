// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM/Defines.h"

class AUTORTFM_DISABLE Class
{
public:
    void Const() const;
};

void ClosedFunction()
{
    // CHECK: CompileErrorCallConst.cpp:[[# @LINE + 4]]:2: error: call to AutoRTFM-disabled function 'Const' from AutoRTFM-enabled function 'ClosedFunction'
    // CHECK: CompileErrorCallConst.cpp:[[# @LINE - 6]]:10: note: declaration of AutoRTFM-disabled function 'Const' here
    // CHECK: CompileErrorCallConst.cpp:[[# @LINE + 2]]:2: note: to fix, either:
    // CHECK: CompileErrorCallConst.cpp:[[# @LINE + 1]]:2: note: see Engine/Source/Runtime/AutoRTFM/Documentation/ModesAndAttributes.md for more information
	Class{}.Const();
}
