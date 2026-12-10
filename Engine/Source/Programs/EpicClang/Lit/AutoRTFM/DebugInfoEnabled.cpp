// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -g -O0 -o %t_linx64.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_linx64.ll --check-prefixes "CHECK"

// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -g -O0 -o %t_linaarch64.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_linaarch64.ll --check-prefixes "CHECK"

#include "AutoRTFM.h"

extern "C" void SomeFunction();

// CHECK-LABEL: define dso_local void @__RTFM.SomeExternalCall
// CHECK:       call preserve_mostcc ptr @"__RTFM.$lookup.SomeFunction"
extern "C" void SomeExternalCall()
{
	SomeFunction();
}

// CHECK: define dso_local void @__RTFM.SomeFunctionPointerArg
// CHECK: @autortfm_lookup_function
extern "C" void SomeFunctionPointerArg(void (*Functor)())
{
	Functor();
}

extern "C" void SomeVarArgsFunction(int X, ...);

// CHECK: define dso_local void @__RTFM.SomeVarArgs
// CHECK: %[[X:[0-9a-zA-Z_.]+]] = call preserve_mostcc ptr @"__RTFM.$lookup.SomeVarArgsFunction"()
// CHECK: call void (i32, ...) %[[X]](
extern "C" void SomeVarArgs()
{
	SomeVarArgsFunction(42, 13.0f, "wow");
}

// CHECK: define dso_local void @__RTFM.SomeVarArgsFunctionPointerArg
// CHECK: @autortfm_lookup_function
extern "C" void SomeVarArgsFunctionPointerArg(void (*Functor(int x, ...)))
{
	Functor(42, 13.0f, "wow");
}

struct SomeType
{
	int X;
	float Y;

	SomeType(int X, float Y) : X(X), Y(Y) {}
};

extern "C" SomeType SomeCalledFunction(int X, float Y)
{
	int MyX = X * 42;

	if (MyX > 13)
	{
		return SomeType(MyX, Y);
	}
	else
	{
		MyX /= -53;
		return SomeType(MyX, Y);	
	}
}

// CHECK: define dso_local i32 @__RTFM.SomeKnownFunctionCall
// CHECK: call i64 @__RTFM.SomeCalledFunction
extern "C" int SomeKnownFunctionCall(float Y, int X)
{
	return SomeCalledFunction(X, Y).X;
}
