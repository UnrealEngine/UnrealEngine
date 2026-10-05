// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "LightSceneId.h"
#include "SceneData.h"
#include "SceneData/SceneDataId.h"

class FLightSceneDataEngine : public SceneData::TDataManager<FLightSceneId>
{
public:
	using Super = SceneData::TDataManager<FLightSceneId>;

	// The data arrays are registered with the manager such that they can share the ID mapping & dirty state tracking.
	explicit FLightSceneDataEngine(SceneData::FLifetimeDomain& InLifetimeDomain)
		: Super(InLifetimeDomain)
	{ }
};
