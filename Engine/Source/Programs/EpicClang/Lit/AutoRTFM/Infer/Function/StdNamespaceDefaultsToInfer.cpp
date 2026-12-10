// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests that functions in the std:: namespace default to AUTORTFM_INFER rather
// than AUTORTFM_ENABLE. This allows STL template instantiations to adapt their
// mode to the types they are used with.
//
// When instantiated with a disabled type, the std:: function infers to disable
// and does not produce a closed variant. When instantiated with an enabled type,
// it infers to enable and gets instrumented normally.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options --implicit-check-not=error:

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

struct AUTORTFM_DISABLE DisabledType
{
	DisabledType() { AnExternalFunction(); }
	DisabledType(const DisabledType&) { AnExternalFunction(); }
	~DisabledType() { AnExternalFunction(); }
};

struct EnabledType
{
	EnabledType() { AnExternalFunction(); }
	EnabledType(const EnabledType&) { AnExternalFunction(); }
	~EnabledType() { AnExternalFunction(); }
};

namespace std
{
	// Declaration without a body — must NOT get infer mode (infer requires a
	// visible body for analysis). Should stay as enable (the default).
	void DeclarationOnly();

	// Simulates an STL template function that copies a value.
	// With a disabled type, this should infer to disable (no closed variant).
	// With an enabled type, this should infer to enable (closed variant created).
	template<typename T>
	void Copy(T& Dst, const T& Src)
	{
		Dst = Src;
		AnExternalFunction();
	}
}

// std::Copy<EnabledType> should infer to enable — __RTFM variant exists.
// CHECK: @__RTFM.{{.*}}Copy{{.*}}EnabledType

// std::Copy<DisabledType> should infer to disable — no __RTFM variant.
// Placed after the EnabledType CHECK so the CHECK-NOT covers the rest of the
// output (RTFM clones are appended after originals).
// CHECK-NOT: @__RTFM.{{.*}}Copy{{.*}}DisabledType

extern "C" AUTORTFM_DISABLE void UseDisabledCopy()
{
	DisabledType A, B;
	std::Copy(A, B);
}

extern "C" void UseEnabledCopy()
{
	std::DeclarationOnly();
	EnabledType A, B;
	std::Copy(A, B);
}
