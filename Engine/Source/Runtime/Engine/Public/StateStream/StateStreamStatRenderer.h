// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/MathFwd.h"

class UWorld;
class FViewport;
class FCanvas;
class FCommonViewportClient;

#define UE_API ENGINE_API

namespace UE::StateStream
{
	/** Stat render callback for 'stat statestream' */
	UE_API int32 RenderStatStateStream(UWorld* World, FViewport* Viewport, FCanvas* Canvas,
		int32 X, int32 Y, const FVector* ViewLocation, const FRotator* ViewRotation);

	/** Stat toggle callback for 'stat statestream' */
	UE_API bool ToggleStatStateStream(UWorld* World, FCommonViewportClient* ViewportClient, const TCHAR* Stream);
}

#undef UE_API
