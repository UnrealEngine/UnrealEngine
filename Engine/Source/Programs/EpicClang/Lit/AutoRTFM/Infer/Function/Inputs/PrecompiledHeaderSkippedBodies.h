// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Compiled into a precompiled header by PrecompiledHeaderSkippedBodies.cpp with
// the parser told to skip function bodies, and compiled directly there as well
// so the two paths can be compared.

#pragma once

#include "AutoRTFM.h"

// Annotated on its own declaration, with the body right here.
AUTORTFM_INFER inline void InferredWithBody()
{
}

// The same case, with the annotation inherited from the enclosing template.
template <typename T>
class AUTORTFM_INFER TInferredHolder
{
public:
	T* Get() const { return Value; }

private:
	T* Value = nullptr;
};
