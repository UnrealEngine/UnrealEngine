// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "SceneData/SceneDataId.h"

namespace SceneData
{

/**
 * Scene primitive ID - used to index primitive SceneData in the renderer.
 * The ID is stable for the lifetime of the primitive in the Scene.
 * The underlying index is guaranteed to never be larger than the high-watermark.
 */
struct FPrimitiveId : public SceneData::TId<FPrimitiveId>
{
	using TId::TId;
};

}

using FPersistentPrimitiveIndex = SceneData::FPrimitiveId;