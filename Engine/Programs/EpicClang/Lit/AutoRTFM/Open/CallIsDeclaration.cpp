// Copyright Epic Games, Inc. All Rights Reserved.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

extern "C" void SomeFunctionDeclaration(void*);

// CHECK: define dso_local void @OpenCallIsDeclaration
// CHECK: call void @SomeFunctionDeclaration
// CHECK-NEXT: ret void
extern "C" void OpenCallIsDeclaration(void* Data)
{
	autortfm_open(&SomeFunctionDeclaration, Data);
}
