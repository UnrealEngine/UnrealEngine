// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Player/VersePlayer.h"

#include "Simulation.player_primitive_data_payload.gen.h"
#include "Simulation.player_primitive_data_context.gen.h"

#define UE_API ENTITYSIMULATION_API

struct FCustomPrimitiveData;

namespace verse
{

class player_primitive_data_payload : public UObject
{
	PLAYER_PRIMITIVE_DATA_PAYLOAD_DEF()
};

class player_primitive_data_context : public UObject
{
	PLAYER_PRIMITIVE_DATA_CONTEXT_DEF()

public:

	TVal<TNonNullPtr<verse::player>> Player{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TVal<TNonNullPtr<verse::entity>> Entity{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TVal<TNonNullPtr<verse::player_primitive_data_payload>> UserData{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };

	// The mesh's live custom primitive data. The dispatcher sets this for the duration of each Signal and
	// clears it after, so a stashed context can't write once the dispatch is done.
	FCustomPrimitiveData* Target = nullptr;
	bool bDirty = false;

	UE_API void WriteFloat(int64 Index, double Value);
	UE_API void WriteVector4(int64 Index, double X, double Y, double Z, double W);
};

} // namespace verse

#undef UE_API
