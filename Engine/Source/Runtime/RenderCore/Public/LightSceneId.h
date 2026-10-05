// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SceneData/SceneDataId.h"

/** Light scene id: the id domain of the scene's light data, stable for the light's lifetime in the scene. */
class FLightSceneId : public SceneData::TId<FLightSceneId>
{
public:
	using TId::TId;
};
