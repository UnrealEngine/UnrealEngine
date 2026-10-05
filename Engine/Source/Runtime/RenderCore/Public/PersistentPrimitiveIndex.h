// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SceneData/SceneDataId.h"

/**
 * Persistent primitive id: the id domain of the scene's primitive data, stable for the primitive's lifetime in the
 * scene. Typed so it cannot be confused with the packed primitive index when used as an argument.
 */
struct FPersistentPrimitiveIndex : public SceneData::TId<FPersistentPrimitiveIndex>
{
	using TId::TId;
};
