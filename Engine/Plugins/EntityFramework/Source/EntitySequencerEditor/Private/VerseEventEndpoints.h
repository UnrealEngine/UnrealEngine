// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Channels/MovieSceneVerseEventChannel.h"
#include "Templates/Function.h"
#include "VerseVM/VVMVerseClass.h"

class UMovieSceneVerseEventSection;

/**
 * Endpoint lookup shared by the Verse event endpoint picker and the scripting API, so both offer the same functions.
 */
namespace UE::EntitySequencerEditor
{
	/** Returns the class of the object Section's track is bound to, or null when the track has no usable binding. */
	UClass* GetBoundObjectClass(const UMovieSceneVerseEventSection& Section);

	/** Calls Callback for each function of VerseClass that a Verse event key can call. Return false from Callback to stop. */
	void ForEachVerseEventEndpoint(UVerseClass& VerseClass, TFunctionRef<bool(const FVerseFunctionDescriptor&)> Callback);

	/** Builds the payload for a key that calls FuncDesc. A default descriptor builds an unbound payload. */
	FMovieSceneVerseEventPayload MakeVerseEventPayload(const FVerseFunctionDescriptor& FuncDesc);
}
