// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EntitySystem/MovieSceneEntityIDs.h"
#include "AnimGenOfflineGeneratorSection.h"

#define UE_API ANIMGENOFFLINERUNTIME_API

namespace UE::AnimGenOffline
{
	struct FAnimGenOfflineGeneratorComponentTypes
	{
		UE_API static FAnimGenOfflineGeneratorComponentTypes* Get();
		UE_API static void Destroy();

		UE::MovieScene::TComponentTypeID<FAnimGenOfflineGeneratorComponentData> Generator;

	private:
		FAnimGenOfflineGeneratorComponentTypes();
	};
}

#undef UE_API
