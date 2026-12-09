// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataflowSimulationBinding.h"
#include "CommonFrameRates.h"
#include "Chaos/CacheCollection.h"
#include "Chaos/CacheManagerActor.h"
#include "Chaos/ChaosCache.h"
#include "Dataflow/DataflowSimulationScene.h"
#include "Fonts/FontMeasure.h"

FDataflowSimulationBinding::FDataflowSimulationBinding(const TWeakPtr<FDataflowSimulationScene>&  InSimulationScene)
	: SimulationScene(InSimulationScene)
{
	if (const TSharedPtr<FDataflowSimulationScene> PreviewScene = SimulationScene.Pin())
	{
		OnSceneTimeRangeUpdated(*PreviewScene);
		PreviewScene->OnTimeRangeUpdated.AddRaw(this, &FDataflowSimulationBinding::OnSceneTimeRangeUpdated);
	}
}

FDataflowSimulationBinding::~FDataflowSimulationBinding()
{
	if (const TSharedPtr<FDataflowSimulationScene> PreviewScene = SimulationScene.Pin())
	{
		PreviewScene->OnTimeRangeUpdated.RemoveAll(this);
	}
}

void FDataflowSimulationBinding::OnSceneTimeRangeUpdated(const FDataflowSimulationScene& Scene)
{
	const FAnimatedRange NewRange(Scene.GetTimeRange()[0], Scene.GetTimeRange()[1]);
	ViewRange = NewRange;
	WorkingRange = NewRange;
}

const UChaosCacheCollection* FDataflowSimulationBinding::GetCacheCollection() const
{
	if (const TSharedPtr<const FDataflowSimulationScene> PreviewScene = SimulationScene.Pin())
	{
		if (const UDataflowSimulationSceneDescription* const SceneDescription = PreviewScene->GetPreviewSceneDescription())
		{
			return SceneDescription->CacheAsset;
		}
	}
	return nullptr;
}

int32 FDataflowSimulationBinding::GetNumCachedFrames() const
{
	const UChaosCacheCollection* const CacheAsset = GetCacheCollection();
	return CacheAsset ? static_cast<int32>(CacheAsset->GetMaxNumFrames()) : 0;
}

float FDataflowSimulationBinding::GetCachedDuration() const
{
	const UChaosCacheCollection* const CacheAsset = GetCacheCollection();
	if (!CacheAsset)
	{
		return 0.f;
	}
	float StartTime = 0.f, EndTime = 0.f;
	CacheAsset->GetCachedTimeRange(StartTime, EndTime);
	return EndTime - StartTime;
}

float FDataflowSimulationBinding::GetCachedStartTime() const
{
	const UChaosCacheCollection* const CacheAsset = GetCacheCollection();
	if (!CacheAsset)
	{
		return 0.f;
	}
	float StartTime = 0.f, EndTime = 0.f;
	CacheAsset->GetCachedTimeRange(StartTime, EndTime);
	return StartTime;
}

float FDataflowSimulationBinding::GetCacheDisplayStartTime() const
{
	if (const TSharedPtr<const FDataflowSimulationScene> PreviewScene = SimulationScene.Pin())
	{
		return PreviewScene->GetTimeRange()[0];
	}
	return 0.f;
}

FFrameRate FDataflowSimulationBinding::GetFrameRate() const
{
	if (const TSharedPtr<const FDataflowSimulationScene> PreviewScene = SimulationScene.Pin())
	{
		return FFrameRate(PreviewScene->GetFrameRate(), 1);
	}
	return FFrameRate();
}

int32 FDataflowSimulationBinding::GetTickResolution() const
{
	return int32(1000);
}

FAnimatedRange FDataflowSimulationBinding::GetViewRange() const
{
	return ViewRange;
}

void FDataflowSimulationBinding::SetViewRange(TRange<double> InRange)
{
	ViewRange = InRange;

	if (WorkingRange.HasLowerBound() && WorkingRange.HasUpperBound())
	{
		WorkingRange = TRange<double>::Hull(WorkingRange, ViewRange);
	}
	else
	{
		WorkingRange = ViewRange;
	}
}

FAnimatedRange FDataflowSimulationBinding::GetWorkingRange() const
{
	return WorkingRange;
}

TRange<FFrameNumber> FDataflowSimulationBinding::GetPlaybackRange() const
{
	if (const TSharedPtr<const FDataflowSimulationScene> PreviewScene = SimulationScene.Pin())
	{
		const float TickResolution = static_cast<float>(GetTickResolution());
		const float StartRange = PreviewScene->GetTimeRange()[0];
		const float EndRange = PreviewScene->GetTimeRange()[1];
		return TRange<FFrameNumber>(
			FFrameNumber(FMath::RoundToInt32(StartRange * TickResolution)),
			FFrameNumber(FMath::RoundToInt32(EndRange * TickResolution))
		);
	}
	return TRange<FFrameNumber>(FFrameNumber(0), FFrameNumber(150)); // default 
}


void FDataflowSimulationBinding::SetPlaybackRange(const TRange<FFrameNumber>& NewRange)
{
	if (const TSharedPtr<FDataflowSimulationScene> PreviewScene = SimulationScene.Pin())
	{
		const float TickResolution = static_cast<double>(GetTickResolution());
		if (TickResolution > 0)
		{
			FVector2f TimeRange = {
				((float)NewRange.GetLowerBoundValue().Value / TickResolution),
				((float)NewRange.GetUpperBoundValue().Value / TickResolution),
			};
			PreviewScene->SetTimeRange(TimeRange);
		}
	}
}


FFrameNumber FDataflowSimulationBinding::GetScrubPosition() const
{
	if (const TSharedPtr<const FDataflowSimulationScene> PreviewScene = SimulationScene.Pin())
	{
		return FFrameNumber(FMath::RoundToInt32(GetScrubTime() * (double)GetTickResolution()));
	}

	return FFrameNumber(0);
}

float FDataflowSimulationBinding::GetScrubTime() const
{
	if (const TSharedPtr<FDataflowSimulationScene> PreviewScene = SimulationScene.Pin())
	{
		return PreviewScene->SimulationTime-PreviewScene->GetTimeRange()[0];
	}

	return 0.0f;
}

namespace UE::Dataflow::Private
{
	/**
	 * Apply the preview-mode / lock policy after a scrub. Cache track enabled + cache present → locked cache
	 * playback (scrub drives OnStartFrameChanged); disabled → live simulation (solver ticks, cache bypassed).
	 */
	static void ApplyScrubPreviewMode(FDataflowSimulationScene& PreviewScene, bool bCachePresent, bool bCacheEnabled)
	{
		if (bCachePresent && bCacheEnabled)
		{
			PreviewScene.SetPreviewMode(EDataflowPreviewMode::CachePlayback);
			PreviewScene.SetSimulationLocked(true);
		}
		else if (bCachePresent)
		{
			PreviewScene.SetPreviewMode(EDataflowPreviewMode::LiveSimulation);
			PreviewScene.SetSimulationLocked(false);
		}
		else
		{
			PreviewScene.SetPreviewMode(EDataflowPreviewMode::Animation);
			PreviewScene.SetSimulationLocked(false);
		}
	}
}

void FDataflowSimulationBinding::SetScrubPosition(FFrameTime ScrubPosition) const
{
	if (const TSharedPtr<FDataflowSimulationScene> PreviewScene = SimulationScene.Pin())
	{
		const float TickResolution = static_cast<float>(GetTickResolution());
		const float ScrubTime = ScrubPosition.AsDecimal() / TickResolution;
		PreviewScene->SimulationTime = ScrubTime + PreviewScene->GetTimeRange()[0];

		UE::Dataflow::Private::ApplyScrubPreviewMode(*PreviewScene, GetNumCachedFrames() > 0, IsCacheEnabled());
	}
}

void FDataflowSimulationBinding::SetScrubTime(const float ScrubTime)
{
	if (const TSharedPtr<FDataflowSimulationScene> PreviewScene = SimulationScene.Pin())
	{
		PreviewScene->SimulationTime = ScrubTime + PreviewScene->GetTimeRange()[0];

		UE::Dataflow::Private::ApplyScrubPreviewMode(*PreviewScene, GetNumCachedFrames() > 0, IsCacheEnabled());
	}
}

float FDataflowSimulationBinding::GetDeltaTime() const
{
	if (const TSharedPtr<FDataflowSimulationScene> PreviewScene = SimulationScene.Pin())
	{
		return PreviewScene->GetDeltaTime();
	}
	return 0.0f;
}

float FDataflowSimulationBinding::GetSequenceLength() const
{
	if (const TSharedPtr<FDataflowSimulationScene> PreviewScene = SimulationScene.Pin())
	{
		return PreviewScene->GetTimeRange()[1] - PreviewScene->GetTimeRange()[0];
	}
	return 0.0f;
}

bool FDataflowSimulationBinding::IsRecordingCache() const 
{ 
	if (const TSharedPtr<FDataflowSimulationScene> PreviewScene = SimulationScene.Pin())
	{
		return PreviewScene->IsRecordingCache();
	}
	return false;
}

void FDataflowSimulationBinding::RecordSimulationCache()
{
	if (const TSharedPtr<FDataflowSimulationScene> PreviewScene = SimulationScene.Pin())
	{
		return PreviewScene->RecordSimulationCache();
	}
}

void FDataflowSimulationBinding::StopRecordingCache()
{
	if (const TSharedPtr<FDataflowSimulationScene> PreviewScene = SimulationScene.Pin())
	{
		PreviewScene->StopRecordingCache();
	}
}

void FDataflowSimulationBinding::ResetSimulationScene()
{
	if (const TSharedPtr<FDataflowSimulationScene> PreviewScene = SimulationScene.Pin())
	{
		const bool bSimulationWasEnabled = PreviewScene->IsSimulationEnabled();
		PreviewScene->RebuildSimulationScene();
		PreviewScene->SetSimulationEnabled(bSimulationWasEnabled);
	}
}

bool FDataflowSimulationBinding::IsSimulationLocked() const
{
	if (const TSharedPtr<FDataflowSimulationScene> PreviewScene = SimulationScene.Pin())
	{
		return PreviewScene->IsSimulationLocked();
	}
	return false;
}

void FDataflowSimulationBinding::SetSimulationLocked(const bool bIsSimulaitonLocked)
{
	if (const TSharedPtr<FDataflowSimulationScene> PreviewScene = SimulationScene.Pin())
	{
		PreviewScene->SetSimulationLocked(bIsSimulaitonLocked);
	}
}

void FDataflowSimulationBinding::FillCacheNames(TArray<FString>& CacheNames) const
{
	CacheNames.Reset();

	// One row per cache manager, labelled with the collection asset name.
	if (const UChaosCacheCollection* const CacheAsset = GetCacheCollection())
	{
		CacheNames.Add(CacheAsset->GetName());
	}
}

bool FDataflowSimulationBinding::IsCacheEnabled() const
{
	if (const TSharedPtr<FDataflowSimulationScene> PreviewScene = SimulationScene.Pin())
	{
		return PreviewScene->IsCacheTrackEnabled();
	}
	return true;
}

void FDataflowSimulationBinding::SetCacheEnabled(bool bEnabled)
{
	if (const TSharedPtr<FDataflowSimulationScene> PreviewScene = SimulationScene.Pin())
	{
		PreviewScene->SetCacheTrackEnabled(bEnabled);
	}
}

void FDataflowSimulationBinding::HandleViewRangeChanged(TRange<double> InRange, EViewRangeInterpolation InInterpolation)
{
	SetViewRange(InRange);
}

void FDataflowSimulationBinding::HandleWorkingRangeChanged(TRange<double> InRange)
{
	WorkingRange = InRange;
}