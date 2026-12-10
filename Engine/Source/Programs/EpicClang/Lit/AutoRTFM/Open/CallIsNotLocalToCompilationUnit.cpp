// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

extern "C" void SomeFunction(void* const Data)
{
	*static_cast<int*>(Data) = 42;
}

// CHECK-LABEL: define dso_local void @OpenCallIsNotLocalToCompilationUnit
// CHECK:       store i32 42
// CHECK-NEXT:  ret void
extern "C" void OpenCallIsNotLocalToCompilationUnit(void* Data)
{
	autortfm_open(&SomeFunction, Data);
}
