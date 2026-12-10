// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Entity.h"

#include "Input.input_evaluation_phase.gen.h"
#include "Input.input_event.gen.h"
#include "Input.logic_input_event.gen.h"
#include "Input.float_input_event.gen.h"
#include "Input.vector_input_event.gen.h"

namespace verse
{

/**
 * C++ counterpart of the Verse `input_event(t)` scene event delivered to Scene Graph input
 * subscribers. All five fields are native, readable from C++ and visible by name in the debugger.
 * `t` is the value type (logic, float or vector3), so Value is held as an FVerseValue and read
 * with Is<bool>() / Is<double>() / Is<FVVector3>() and AsChecked. Native code never constructs
 * these directly: it calls the Verse factory for the value type it has (MakeLogicInputEvent,
 * MakeFloatInputEvent, MakeVectorInputEvent in PlayerInput.native.verse), which builds the
 * matching subclass below.
 */
class input_event : public UObject
{
	INPUT_EVENT_BODY()

public:
	TVal<TNonNullPtr<verse::player>> Player{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TVal<TNonNullPtr<verse::input_action>> Action{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	// FVerseValue has no default constructor; the factory fills the value in before any read.
	TVal<FVerseValue> Value{ FVerseValue::EConstruct::UninitializedValue };
	TVal<Einput_evaluation_phase> Phase;
	TVal<double> ElapsedSeconds;
};

class logic_input_event : public input_event
{
	LOGIC_INPUT_EVENT_BODY()
};

class float_input_event : public input_event
{
	FLOAT_INPUT_EVENT_BODY()
};

class vector_input_event : public input_event
{
	VECTOR_INPUT_EVENT_BODY()
};

} // namespace verse
