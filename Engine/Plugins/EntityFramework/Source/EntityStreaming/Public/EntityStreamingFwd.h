// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EngineDefines.h"
#include "HAL/Platform.h"

namespace verse {
class entity;
}

namespace UE::EntityStreaming::Config
{
#if UE_ENABLE_DEBUG_DRAWING
	extern bool DebugDraw;
#endif // UE_ENABLE_DEBUG_DRAWING
};

enum class EStreamingGenerationType : uint8
{
	PlayInEditor,
	EditorGame,
	Cooking,
	Game
};

enum class Eentity_streaming_policy : uint8;
using EEntityStreamingPolicy = Eentity_streaming_policy;

enum class Echildren_streaming_policy : uint8;
using EChildrenStreamingPolicy = Echildren_streaming_policy;

enum ENetMode : int;

struct FEntityOwnedEntitiesAccess
{
	static TArray<TObjectPtr<UObject>>& Get(TNotNull<verse::entity*> InEntity);
};