// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

// The Renderer module is not part of server builds.
#if !UE_SERVER

#include "Containers/Map.h"
#include "PrimitiveComponentId.h"
#include "SceneExtensions.h"

class FNaniteGeometryCollectionSceneProxy;

/** Tracks the geometry collection states. */
class FGeometryCollectionSceneExtension : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(GEOMETRYCOLLECTIONENGINE_API, FGeometryCollectionSceneExtension);

public:
	using ISceneExtension::ISceneExtension;

	//~ ISceneExtension interface
	virtual ISceneExtensionUpdater* CreateUpdater() override;

	/** Records that the proxy wrote new piece transforms this frame. */
	static void NotifyTransformsWritten(FNaniteGeometryCollectionSceneProxy& InProxy);

private:
	class FUpdater;

	struct FWrittenProxy
	{
		/** May be stale. Only used once it is found to be the proxy the scene holds for the component. */
		FNaniteGeometryCollectionSceneProxy* Proxy = nullptr;
		/** Frame of the first scene update after the last write. MAX_uint64 until that update. */
		uint64 UpdateFrameCounter = MAX_uint64;
	};

	TMap<FPrimitiveComponentId, FWrittenProxy> WrittenProxies;
};

#endif // !UE_SERVER
