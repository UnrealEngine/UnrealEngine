// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreGlobals.h"

namespace UE::StateStream
{
	/** Producer type of the world's game-thread producer. A type, not an object: it names the lane its streams
	 *  are declared in (REGISTER_ENTITY_STATE_STREAM) and gives its id (GetProducerTypeId). */
	struct FGameProducerType
	{
		/** Its streams are written from the game thread, or from parallel work the game thread tagged as its own. */
		static bool IsProducerThread()
		{
			return IsInGameThread() || IsInParallelGameThread();
		}
	};

	/** Consumer type of a scene's render-thread consumer. A type, not an object: it gives the id
	 *  (GetConsumerTypeId) that picks the consumer proxies the renderer reads on every stream. */
	struct FRenderConsumerType
	{
		/** Its consumer is read from the rendering thread, or from parallel work the rendering thread tagged as its own.
		 *  Not IsInParallelRenderingThread: outside shipping it accepts any thread but the game thread. */
		static bool IsConsumerThread()
		{
			return IsInRenderingThread() || FTaskTagScope::IsCurrentTag(ETaskTag::EParallelRenderingThread);
		}
	};

	/** Specialize with DECLARE_STATE_STREAM_SCENE_DATA_ID to have the renderer allocate scene data per entity of EntityType, keyed by
	 *  that id. Specializations live on the renderer side, so the id type is never visible where the entity is declared.
	 *  The specialization must be visible wherever the consumer walks that entity type. */
	template<typename EntityType>
	struct TEntitySceneDataId
	{
	};
}

/** Binds a scene data id type to an entity type. E.g., DECLARE_STATE_STREAM_SCENE_DATA_ID(UE::StateStream::SkyLight::FEntity, int32); */
#define DECLARE_STATE_STREAM_SCENE_DATA_ID(EntityType, SceneDataIdType) \
	template<> \
	struct UE::StateStream::TEntitySceneDataId<EntityType> \
	{ \
		using Type = SceneDataIdType; \
	}
