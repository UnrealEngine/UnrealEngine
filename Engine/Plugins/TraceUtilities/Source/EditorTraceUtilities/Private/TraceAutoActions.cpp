// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TraceAutoActions.h"

#include "HAL/PlatformProcess.h"

// EditorTraceUtilities
#include "EditorTraceUtilities.h"
#include "TraceStoreUtils.h"
#include "UnrealInsightsLauncher.h"

namespace UE::EditorTraceUtilities
{

FTraceAutoActions::FTraceAutoActions()
{
	TraceStartedHandle = FTraceAuxiliary::OnTraceStarted.AddRaw(this, &FTraceAutoActions::OnTraceStarted);
	TraceStoppedHandle = FTraceAuxiliary::OnTraceStopped.AddRaw(this, &FTraceAutoActions::OnTraceStopped);
	SnapshotSavedHandle = FTraceAuxiliary::OnSnapshotSaved.AddRaw(this, &FTraceAutoActions::OnSnapshotSaved);
}

FTraceAutoActions::~FTraceAutoActions()
{
	FTraceAuxiliary::OnTraceStarted.Remove(TraceStartedHandle);
	FTraceAuxiliary::OnTraceStopped.Remove(TraceStoppedHandle);
	FTraceAuxiliary::OnSnapshotSaved.Remove(SnapshotSavedHandle);

	if (OpenLiveSessionTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(OpenLiveSessionTickerHandle);
	}
}

void FTraceAutoActions::OnTraceStarted(FTraceAuxiliary::EConnectionType InTraceType, const FString& InTraceDestination)
{
	// A network trace that gets interrupted never broadcasts OnTraceStopped, so its pending open must not outlive the next trace start.
	if (OpenLiveSessionTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(OpenLiveSessionTickerHandle);
		OpenLiveSessionTickerHandle.Reset();
	}

	if (InTraceType != FTraceAuxiliary::EConnectionType::Network
		|| TraceUtilitiesSettings::GetAutoOpenMode() != TraceUtilitiesSettings::EAutoOpenMode::OpenLiveSessionOnTraceStart)
	{
		return;
	}

	// The store needs a moment to register the new session before Insights can open it.
	constexpr float OpenLiveSessionDelay = 1.0f;

	OpenLiveSessionTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateRaw(this, &FTraceAutoActions::OpenLiveSession), OpenLiveSessionDelay);
}

bool FTraceAutoActions::OpenLiveSession(float DeltaTime)
{
	OpenLiveSessionTickerHandle.Reset();

	FUnrealInsightsLauncher::Get()->TryOpenTraceFromDestination(FTraceAuxiliary::GetTraceDestinationString());

	return false;
}

void FTraceAutoActions::OnTraceStopped(FTraceAuxiliary::EConnectionType InTraceType, const FString& InTraceDestination)
{
	const TraceUtilitiesSettings::EAutoOpenMode AutoOpenMode = TraceUtilitiesSettings::GetAutoOpenMode();

	// Live sessions only exist for network traces, so the live mode opens file traces once they are stopped.
	bool bOpenAfterTrace = AutoOpenMode == TraceUtilitiesSettings::EAutoOpenMode::OpenInsightsAfterTrace
		|| (AutoOpenMode == TraceUtilitiesSettings::EAutoOpenMode::OpenLiveSessionOnTraceStart && InTraceType == FTraceAuxiliary::EConnectionType::File);

	if (OpenLiveSessionTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(OpenLiveSessionTickerHandle);
		OpenLiveSessionTickerHandle.Reset();

		// The trace stopped before the scheduled live session open, which would no longer find it: open it now, while it is still connected.
		bOpenAfterTrace = true;
	}

	if (bOpenAfterTrace)
	{
		FUnrealInsightsLauncher::Get()->TryOpenTraceFromDestination(InTraceDestination);
	}

	if (TraceUtilitiesSettings::GetBool(TraceUtilitiesSettings::ShowInExplorerAfterTrace))
	{
		if (InTraceType == FTraceAuxiliary::EConnectionType::Network)
		{
			TraceStoreUtils::ExploreTraceStoreDirectory(TraceStoreUtils::ESelectLatestTraceCriteria::ModifiedTime);
		}
		else if (InTraceType == FTraceAuxiliary::EConnectionType::File)
		{
			FPlatformProcess::ExploreFolder(*InTraceDestination);
		}
	}
}

void FTraceAutoActions::OnSnapshotSaved(FTraceAuxiliary::EConnectionType InTraceType, const FString& InTraceDestination)
{
	if (TraceUtilitiesSettings::GetAutoOpenMode() != TraceUtilitiesSettings::EAutoOpenMode::Never)
	{
		if (InTraceType == FTraceAuxiliary::EConnectionType::Network)
		{
			TraceStoreUtils::OpenLatestTraceFromFolder(TraceStoreUtils::GetTraceStorePath(),
				TraceStoreUtils::ESelectLatestTraceCriteria::CreatedTime);
		}
		else if (InTraceType == FTraceAuxiliary::EConnectionType::File)
		{
			FUnrealInsightsLauncher::Get()->TryOpenTraceFromDestination(InTraceDestination);
		}
	}

	if (TraceUtilitiesSettings::GetBool(TraceUtilitiesSettings::ShowInExplorerAfterTrace))
	{
		if (InTraceType == FTraceAuxiliary::EConnectionType::Network)
		{
			TraceStoreUtils::ExploreTraceStoreDirectory(TraceStoreUtils::ESelectLatestTraceCriteria::CreatedTime);
		}
		else if (InTraceType == FTraceAuxiliary::EConnectionType::File)
		{
			FPlatformProcess::ExploreFolder(*InTraceDestination);
		}
	}
}

} // namespace UE::EditorTraceUtilities
