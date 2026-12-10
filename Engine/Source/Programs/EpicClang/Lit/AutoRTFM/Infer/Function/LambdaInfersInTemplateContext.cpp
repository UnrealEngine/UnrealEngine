// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests that lambdas defined inside template functions default to infer mode
// when no enclosing scope has an explicit AutoRTFM attribute. This allows
// template code like PushCommand<T> to propagate the mode of its template
// arguments through lambdas that call template-dependent functions.
//
// The lambda is defined inside the template function ProcessCommand<T> and
// calls T::Execute() which is disabled. The lambda infers to disable, which
// propagates up through ProcessCommand, and the error appears at the call
// to ProcessCommand in the enabled Caller function.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o /dev/null %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

struct AUTORTFM_DISABLE DisabledCommand
{
	static void Execute() {}
};

// The lambda is defined inside this template function body. Its DeclContext
// is ProcessCommand<T>, which is a function template specialization — so the
// lambda is in a template context and should default to infer mode.
template <typename T>
void ProcessCommand()
{
	auto CommandFunction = [](void* Instance)
	{
		static_cast<T*>(Instance)->Execute();
	};
	CommandFunction(nullptr);
}

// ProcessCommand<DisabledCommand> infers to disable because the lambda inside
// it calls DisabledCommand::Execute() which is disabled.
// CHECK:      error:{{.*}}call to AutoRTFM-disabled function
// CHECK:      via AutoRTFM-inferred function '{{.*}}ProcessCommand<DisabledCommand>{{.*}}'
// CHECK:      via AutoRTFM-inferred lambda 'operator()'
extern "C" void Caller()
{
	ProcessCommand<DisabledCommand>();
}
