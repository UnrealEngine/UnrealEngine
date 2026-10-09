// Copyright Epic Games, Inc. All Rights Reserved.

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
}
