// Copyright Epic Games, Inc. All Rights Reserved.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

// CHECK: define dso_local void @RecursiveOpen
extern "C" void RecursiveOpen(char& X)
{
	AutoRTFM::Open([&]
	{
		RecursiveOpen(X);
	});
}
