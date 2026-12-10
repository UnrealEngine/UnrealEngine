// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "SceneLightId.h"
#include "SceneData.h"
#include "SceneData/SceneDataId.h"

class FLightSceneDataEngine : public SceneData::TDataManager<SceneData::FLightId>
{
public:
	using Super = SceneData::TDataManager<SceneData::FLightId>;

	// The data arrays are registered with the manager such that they can share the ID mapping & dirty state tracking.
	explicit FLightSceneDataEngine(SceneData::FLifetimeDomain& InLifetimeDomain)
		: Super(InLifetimeDomain)
	{ }
};
