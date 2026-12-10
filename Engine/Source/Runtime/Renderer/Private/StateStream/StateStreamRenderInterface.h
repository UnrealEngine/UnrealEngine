// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "ScenePrivate.h"
#include "StateStreamSceneExtension.h"

namespace UE::StateStream
{
	/** The consumer reading this scene's streams, or null when the scene never resolved a manager. Every
	 *  render-side query goes through it, since a query is only meaningful against its subscribed streams. */
	inline FRenderStateStreamConsumer* GetRenderConsumer(FScene* Scene)
	{
		if (Scene)
		{
			if (const FStateStreamSceneExtension* SceneExtension = Scene->GetExtensionPtr<FStateStreamSceneExtension>())
			{
				return SceneExtension->StateStreamConsumer.Get();
			}
		}
		return nullptr;
	}
}
