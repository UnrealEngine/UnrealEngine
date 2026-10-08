// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SceneData/SceneDataId.h"

namespace SceneData
{

/** 
 * Light scene data id: the id domain of the scene's light data.
 * Stable for the light's lifetime in the scene. 
 */
class FLightId : public SceneData::TId<FLightId>
{
public:
	using TId::TId;
};

}

using FLightSceneId = SceneData::FLightId;
