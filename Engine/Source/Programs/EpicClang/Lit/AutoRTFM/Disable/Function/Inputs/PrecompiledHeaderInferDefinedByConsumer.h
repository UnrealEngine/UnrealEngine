// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Compiled into a precompiled header by
// PrecompiledHeaderInferDefinedByConsumer.cpp, which also compiles it directly
// so the two paths can be compared. Everything here is legitimate: the header
// declares, the translation unit defines.

#pragma once

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

// Declared AUTORTFM_INFER in the header with the definition in the translation
// unit that consumes it. This is the ordinary arrangement for a function that
// is not inline, and a prefix has no basis for judging it: the main file it is
// a prefix of has not been read yet.
AUTORTFM_INFER void DefinedByConsumer();

// A member function in the same arrangement, declared in the class and defined
// out of line by the consumer.
struct FThing
{
	AUTORTFM_INFER void Method();
};

inline void CallsBoth()
{
	DefinedByConsumer();
	FThing{}.Method();
}
