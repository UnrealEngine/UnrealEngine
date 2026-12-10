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
	if (InTraceType != FTraceAuxiliary::EConnectionType::Network
		|| !TraceUtilitiesSettings::GetBool(TraceUtilitiesSettings::OpenLiveSessionOnTraceStart))
	{
		return;
	}

	// The store needs a moment to register the new session before Insights can open it.
	constexpr float OpenLiveSessionDelay = 1.0f;

	if (OpenLiveSessionTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(OpenLiveSessionTickerHandle);
	}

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
	if (TraceUtilitiesSettings::GetBool(TraceUtilitiesSettings::OpenInsightsAfterTrace))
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
	if (TraceUtilitiesSettings::GetBool(TraceUtilitiesSettings::OpenInsightsAfterTrace))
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
