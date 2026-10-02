// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "LightSceneId.h"
#include "SceneData.h"

struct FLightSceneDataTraits
{
	using FIdType = FLightSceneId;
	static FORCEINLINE int32 IdToIndex(FIdType Id) { return Id.GetIndex(); }
};

class FLightSceneDataEngine : public SceneData::TDataManager<FLightSceneDataTraits>
{
public:
	// The data arrays are registered with the manager such that they can share the ID mapping & dirty state tracking.
	explicit FLightSceneDataEngine(SceneData::FLifetimeDomain& InLifetimeDomain)
		: SceneData::TDataManager<FLightSceneDataTraits>(InLifetimeDomain)
	{ }
};
