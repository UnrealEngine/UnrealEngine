// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options

// Tests that when an inferred function calls another inferred function inside
// an open-only block (!autortfm_is_closed()), and the callee infers to
// disabled, the disable does NOT propagate to the caller through the guarded
// call.

// OpenWrapper should infer to enable (not disable), because its only call
// to the functor is guarded by !autortfm_is_closed().
// CHECK: void @__RTFM.Caller()

#include "AutoRTFM.h"

extern "C" AUTORTFM_DISABLE void DisabledFunction();

// Mimics AutoRTFM::Open(): calls the functor only in open-only context.
// This is a template function, so it defaults to infer.
template <typename FunctorType>
void OpenWrapper(const FunctorType& Functor)
{
	if (!autortfm_is_closed())
	{
		Functor();
	}
}

// A template function that creates a lambda calling disabled code and passes
// it to OpenWrapper. The lambda is defined inside this template context, so
// it gets infer mode. It will infer to disabled because it calls
// DisabledFunction(). OpenWrapper should NOT infer to disabled because its
// call to the lambda is guarded.
template <typename T>
void TemplateFunction()
{
	OpenWrapper([]
	{
		DisabledFunction();
	});
}

// Caller is enabled and calls TemplateFunction. Since OpenWrapper should infer
// to enable, this should compile without error.
extern "C" void Caller()
{
	TemplateFunction<int>();
}
