// Copyright Epic Games, Inc. All Rights Reserved.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

static void MutuallyRecursiveCallee(char& X);

// CHECK: define dso_local void @MutuallyRecursiveOpen
extern "C" void MutuallyRecursiveOpen(char& X)
{
	AutoRTFM::Open([&]
	{
		MutuallyRecursiveCallee(X);
	});
}

void MutuallyRecursiveCallee(char& X)
{
	AutoRTFM::Open([&]
	{
		MutuallyRecursiveOpen(X);
	});
}
