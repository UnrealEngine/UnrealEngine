// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s

// Tests that extern template declarations do NOT get infer mode.
// The body exists in the AST (from the template definition) but is not
// instantiated in this TU, so InferModes() cannot analyze it.

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

template <int N>
struct Outer
{
	struct Inner
	{
		void Method(int X);
	};
};

// Definition available in the header — but extern template prevents instantiation.
template <int N>
void Outer<N>::Inner::Method(int X)
{
	AnExternalFunction();
}

// Explicit instantiation declaration — body NOT instantiated in this TU.
extern template void Outer<32>::Inner::Method(int);

// Must not error with "must have a visible body".
void UseIt()
{
	Outer<32>::Inner I;
	I.Method(42);
}
