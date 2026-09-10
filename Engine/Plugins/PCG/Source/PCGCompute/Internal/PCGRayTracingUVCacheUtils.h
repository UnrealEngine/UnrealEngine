// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FSceneInterface;

namespace PCGRayTracingUVCache
{
	/** Enable the PCG ray tracing UV cache for a given scene. */
	PCGCOMPUTE_API void RequestEnable_GameThread(FSceneInterface* SceneInterface);
}
