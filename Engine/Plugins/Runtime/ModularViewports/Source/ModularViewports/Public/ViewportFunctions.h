// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "ShowFlags.h"
#include "Templates/UniquePtr.h"

class FCanvas;
class FSceneViewFamilyContext;
class FViewport;
class UWorld;

#define UE_API MODULARVIEWPORTS_API

namespace UE::Engine
{
	/** Creates a view family with typical defaults for rendering Game Instance content.
	 * 
	 * Sets up a realtime FSceneViewFamilyContext with engine show flag overrides, HDR viewport state, and a default screen percentage driver.
	 */
	UE_API TUniquePtr<FSceneViewFamilyContext> MakeGameplayViewFamily(const FViewport& Viewport, const UWorld& World);

	/** Renders the given view family to the given canvas using the renderer module (if allowed). */
	UE_API bool TryRenderViewFamily(FSceneViewFamilyContext& ViewFamily, FCanvas& Canvas);
}

#undef UE_API
