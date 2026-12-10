// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s

// Tests that functions defined in local structs inside class template member
// functions get infer mode. Their behavior depends on the template arguments
// of the enclosing class template, so they must adapt their mode accordingly.

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

struct AUTORTFM_DISABLE DisabledType
{
	static void StaticMethod() { AnExternalFunction(); }
};

template <typename T>
struct Outer
{
	static void Get()
	{
		// Local struct inside a class template member function.
		// Its methods depend on T and should get infer mode.
		struct LocalStruct
		{
			static void CallT()
			{
				T::StaticMethod();
			}
		};
		LocalStruct::CallT();
	}
};

// Outer<DisabledType>::Get() infers to disable because CallT calls disabled code.
// Calling it from a disabled context should not produce an error.
AUTORTFM_DISABLE void UseIt()
{
	Outer<DisabledType>::Get();
}
