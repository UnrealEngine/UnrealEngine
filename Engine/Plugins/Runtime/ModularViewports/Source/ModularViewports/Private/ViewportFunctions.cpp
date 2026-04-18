// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewportFunctions.h"
#include "CanvasTypes.h"
#include "EngineModule.h"
#include "RendererInterface.h"
#include "LegacyScreenPercentageDriver.h"
#include "SceneView.h"
#include "ShowFlags.h"
#include "UnrealClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"

namespace UE::Engine
{
	TUniquePtr<FSceneViewFamilyContext> MakeGameplayViewFamily(const FViewport& Viewport, const UWorld& World)
	{
		TUniquePtr<FSceneViewFamilyContext> ViewFamily = MakeUnique<FSceneViewFamilyContext>(
			FSceneViewFamily::ConstructionValues(&Viewport, World.Scene, ESFIM_Game)
				.SetRealtimeUpdate(true)
		);
		EngineShowFlagOverride(ESFIM_Game, ViewFamily->ViewMode, ViewFamily->EngineShowFlags, false);

		ViewFamily->bIsHDR = Viewport.IsHDRViewport();

		if (ViewFamily->GetScreenPercentageInterface() == nullptr)
		{
			ViewFamily->SetScreenPercentageInterface(new FLegacyScreenPercentageDriver(*ViewFamily, 1.0));
		}

		return ViewFamily;
	}

	bool TryRenderViewFamily(FSceneViewFamilyContext& ViewFamily, FCanvas& Canvas)
	{
		if (FSlateApplication::Get().GetPlatformApplication()->IsAllowedToRender())
		{
			GetRendererModule().BeginRenderingViewFamily(&Canvas, &ViewFamily);
			Canvas.Flush_GameThread();
			return true;
		}
		return false;
	}
}
