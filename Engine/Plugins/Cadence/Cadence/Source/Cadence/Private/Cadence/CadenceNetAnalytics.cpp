// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cadence/CadenceNetAnalytics.h"

#include "AnalyticsEventAttribute.h"
#include "Interfaces/IAnalyticsProvider.h"

void FCadenceServerAnalyticsData::SendAnalytics()
{
	const TSharedPtr<IAnalyticsProvider>& Provider = Aggregator->GetAnalyticsProvider();
	if (!Provider.IsValid())
	{
		return;
	}

	FCadenceAnalyticsSnapshot Snapshot = Accumulated;
	if (const UCadenceSubsystem* LiveSubsystem = Subsystem.Get())
	{
		Snapshot.Accumulate(LiveSubsystem->GetAnalyticsSnapshot());
	}

	static const FString EventName = TEXT("Cadence.ServerStats");
	TArray<FAnalyticsEventAttribute> Attributes = MakeAnalyticsEventAttributeArray(
		TEXT("EverEngaged"), Snapshot.bEverEngaged,
		TEXT("FrameModel"), Snapshot.FrameModel,
		TEXT("ValidityVerdict"), Snapshot.ValidityVerdict,
		TEXT("PeakClientManagers"), Snapshot.PeakClientManagers,
		TEXT("FixedDeltaTime"), Snapshot.FixedDeltaTime,
		TEXT("ClampedFrames"), Snapshot.NumClampedFrames,
		TEXT("DiscardedSeconds"), Snapshot.DiscardedSeconds,
		TEXT("PeakFullResimObjects"), Snapshot.PeakFullResimObjects
	);
	Aggregator->AppendGameInstanceAttributes(Attributes);
	Provider->RecordEvent(EventName, Attributes);
}
