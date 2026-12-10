// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
EngineStreamingAnalyticsDebug.cpp: debug cvar and on-screen hud for the streaming quality stats.
=============================================================================*/

#include "Analytics/EngineStreamingAnalyticsDebug.h"

#if !UE_BUILD_SHIPPING

#include "CanvasItem.h"
#include "CoreGlobals.h"
#include "Debug/DebugDrawService.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AssertionMacros.h"

namespace UE::Analytics::Streaming
{
	static void OnStreamingAnalyticsDebugChanged(IConsoleVariable* Var)
	{
		FStreamingQualityDebugHud::Get().SetEnabled(Var->GetInt() != 0);
	}

	static TAutoConsoleVariable<float> CVarStreamingAnalyticsDebugXPos(
		TEXT("Analytics.Streaming.Debug.X"),
		64.f,
		TEXT("Canvas X position of streaming analytics debug hud."),
		ECVF_Default);

	static TAutoConsoleVariable<float> CVarStreamingAnalyticsDebugYPos(
		TEXT("Analytics.Streaming.Debug.Y"),
		96.f,
		TEXT("Canvas Y position of streaming analytics debug hud."),
		ECVF_Default);

	static TAutoConsoleVariable<int32> CVarStreamingAnalyticsDebug(
		TEXT("Analytics.Streaming.Debug"),
		0,
		TEXT(
			"Debug only, compiled out in shipping. When non-zero, draws a hud line per slot with its current wanting ratio and time-in-bad accrual state.\n")
		TEXT("Requires Analytics.Streaming.Enabled != 0 for the numbers to advance."),
		FConsoleVariableDelegate::CreateStatic(&OnStreamingAnalyticsDebugChanged),
		ECVF_Default);

	FStreamingQualityDebugHud& FStreamingQualityDebugHud::Get()
	{
		static FStreamingQualityDebugHud Instance;

		return Instance;
	}

	void FStreamingQualityDebugHud::SetEnabled(bool bEnabled)
	{
		check(IsInGameThread());

		if (bEnabled == DrawHandle.IsValid())
		{
			return;
		}

		if (bEnabled)
		{
			DrawHandle = UDebugDrawService::Register(TEXT("Game"), FDebugDrawDelegate::CreateRaw(this, &FStreamingQualityDebugHud::Draw));
		}
		else
		{
			UDebugDrawService::Unregister(DrawHandle);
			DrawHandle.Reset();
		}
	}

	const TCHAR* FStreamingQualityDebugHud::SlotDisplayName(EStreamingQualitySlot Slot)
	{
		switch (Slot)
		{
		case EStreamingQualitySlot::RenderTextureAssets: return TEXT("RenderTextureAssets");
		case EStreamingQualitySlot::RenderStaticMeshAssets: return TEXT("RenderStaticMeshAssets");
		case EStreamingQualitySlot::RenderSkeletalMeshAssets: return TEXT("RenderSkeletalMeshAssets");
		default: return TEXT("Unknown");
		}
	}

	void FStreamingQualityDebugHud::Draw(UCanvas* Canvas, APlayerController* /*PlayerController*/)
	{
		if (Canvas == nullptr || GEngine == nullptr)
		{
			return;
		}

		const UFont* Font = GEngine->GetSmallFont();
		if (Font == nullptr)
		{
			return;
		}

		const FStreamingQualitySamplerConfig Config = FStreamingQualitySamplerConfig::Get();
		const float X = CVarStreamingAnalyticsDebugXPos.GetValueOnGameThread();
		float Y = CVarStreamingAnalyticsDebugYPos.GetValueOnGameThread();
		const float LineHeight = Font->GetMaxCharHeight();

		if (!Config.bEnabled)
		{
			FCanvasTextItem Disabled(FVector2D(X, Y), FText::FromString(TEXT("Streaming: sampler off (set Analytics.Streaming.Enabled 1)")), Font, FLinearColor::Yellow);
			Disabled.EnableShadow(FLinearColor::Black);
			Canvas->DrawItem(Disabled);

			return;
		}

		for (int32 SlotIndex = 0; SlotIndex < static_cast<int32>(EStreamingQualitySlot::Num); ++SlotIndex)
		{
			const EStreamingQualitySlot Slot = static_cast<EStreamingQualitySlot>(SlotIndex);
			const FStreamingQualityStats Stats = GetStreamingQualityStats(Slot);
			const FStreamingResidencyStats& Residency = Stats.LastResidencySample;

			const float WantingRatio = Residency.GetWantingRatio();
			const bool bInBad = Residency.NumTracked > 0 && WantingRatio > Config.BadThreshold;

			const FString Line = FString::Printf(TEXT("Streaming[%s]: %s  wanting=%.1f%%  tracked=%d  timeInBad=%.1fs  converged=%d"),
				SlotDisplayName(Slot),
				bInBad ? TEXT("BAD ") : TEXT("GOOD "),
				WantingRatio * 100.f,
				Residency.NumTracked,
				Stats.Metrics.TimeInBadSec,
				Stats.Metrics.bConverged ? 1 : 0);

			FCanvasTextItem TextItem(FVector2D(X, Y), FText::FromString(Line), Font, bInBad ? FLinearColor::Red : FLinearColor::Green);
			TextItem.EnableShadow(FLinearColor::Black);
			Canvas->DrawItem(TextItem);

			Y += LineHeight;
		}
	}
} // namespace UE::Analytics::Streaming

#endif // !UE_BUILD_SHIPPING
