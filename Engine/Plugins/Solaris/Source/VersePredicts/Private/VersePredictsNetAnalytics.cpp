// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VersePredictsNetAnalytics.h"

#if WITH_ENGINE

#include "AnalyticsEventAttribute.h"
#include "Interfaces/IAnalyticsProvider.h"
#include "VersePredictsModuleHooks.h"

void FVersePredictsServerAnalyticsData::SendAnalytics()
{
	TArray<FAnalyticsEventAttribute> Attributes;
	PredictsHooks::ServerAppendNetAnalytics(Attributes);

	const TSharedPtr<IAnalyticsProvider>& Provider = Aggregator->GetAnalyticsProvider();
	if (!Provider.IsValid())
	{
		return;
	}

	static const FString EventName = TEXT("VersePredicts.ServerStats");
	Aggregator->AppendGameInstanceAttributes(Attributes);
	Provider->RecordEvent(EventName, Attributes);
}

#endif // WITH_ENGINE
