// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests that AUTORTFM_IMPLICIT_ENABLE on a parameter overrides the template-
// context inference for naked lambdas. Even though the lambda is inside a
// template context and would normally infer, the implicit enable attribute
// takes precedence — matching the AutoRTFM::Transact([] { ... }) pattern.
//
// The lambda calls a disabled function. Because AUTORTFM_IMPLICIT_ENABLE
// forces the lambda to enable mode, the error fires inside the lambda (not
// propagated up to the caller).

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o /dev/null %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

extern "C" AUTORTFM_DISABLE void DisabledFunction();

template<typename FunctorType>
void CallClosedFunctor(AUTORTFM_IMPLICIT_ENABLE FunctorType&& Func)
{
	Func();
}

// The lambda is passed naked to an AUTORTFM_IMPLICIT_ENABLE parameter, so it
// is forced to enable. The error fires because the enabled lambda calls a
// disabled function.
// CHECK:      error:{{.*}}call to AutoRTFM-disabled function
extern "C" void CallLambda()
{
	CallClosedFunctor([]
	{
		DisabledFunction();
	});
}
