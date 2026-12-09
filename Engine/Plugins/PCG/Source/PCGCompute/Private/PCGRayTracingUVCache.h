// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "RHIResources.h"
#include "SceneExtensions.h"
#include "ScenePrimitiveDataEngine.h"

#if RHI_RAYTRACING

/** Scene extension that caches per-primitive UV SRV pointers for PCG GPU ray tracing. */
class FPCGRayTracingUVCacheExtension : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(PCGCOMPUTE_API, FPCGRayTracingUVCacheExtension);

public:
	struct FCachedEntry
	{
		FShaderResourceViewRHIRef BufferSRV = nullptr;
		uint32 NumCoordinates = 0;
	};

	explicit FPCGRayTracingUVCacheExtension(FScene& InScene);

	static bool ShouldCreateExtension(FScene& Scene);
	virtual ISceneExtensionUpdater* CreateUpdater() override;

	bool IsEnabled() const { return bEnabled; }
	void RequestEnable() { bEnableRequested = true; }

	/** Cached UV data per primitive. Entries are freed automatically with the persistent id. */
	FScenePrimitiveData::TDataArraySparse<FCachedEntry> Cache;

	using FCacheWriteView = decltype(Cache.GetWriteView());

private:
	friend class FPCGRayTracingUVCacheUpdater;

	/** Set once PCG has asked for the cache, before it has been built. */
	bool bEnableRequested = false;

	/** Set after initial build completes. */
	bool bEnabled = false;
};

#endif // RHI_RAYTRACING
