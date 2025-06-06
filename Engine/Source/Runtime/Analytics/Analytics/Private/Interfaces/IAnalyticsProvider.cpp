// Copyright Epic Games, Inc. All Rights Reserved.

#include "Interfaces/IAnalyticsProvider.h"
#include "Analytics.h"

void IAnalyticsProvider::CheckForDuplicateAttributes(const FString& EventName, const TArray<FAnalyticsEventAttribute>& Attributes)
{
#if UE_BUILD_DEBUG || UE_BUILD_DEVELOPMENT
	// Expose events that have duplicate attribute names. Not only does this provide ambiguous event data, in general this is not handled by all the analytics backends in any consistent manner.
	for (int32 indexA = 0; indexA < Attributes.Num(); ++indexA)
	{
		const FString& AttributeName = Attributes[indexA].GetName();

		for (int32 indexB = indexA+1; indexB < Attributes.Num(); ++indexB)
		{
			if (AttributeName == Attributes[indexB].GetName())
			{
				UE_LOG(LogAnalytics, Warning, TEXT("Duplicate Attributes %s Found For Event %s"), *AttributeName, *EventName);
			}
		}
	}
#endif
}

void IAnalyticsProvider::CheckForDuplicateAttributes(const FString& EventName, const TArray<FAnalyticsEventAttribute>& AttributesA, const TArray<FAnalyticsEventAttribute>& AttributesB)
{
#if UE_BUILD_DEBUG || UE_BUILD_DEVELOPMENT
	// Expose events that have duplicate attribute names. Not only does this provide ambiguous event data, in general this is not handled by all the analytics backends in any consistent manner.
	for (int32 indexA = 0; indexA < AttributesA.Num(); ++indexA)
	{
		const FString& AttributeName = AttributesA[indexA].GetName();

		for (int32 indexB = 0; indexB < AttributesB.Num(); ++indexB)
		{
			if (AttributeName == AttributesB[indexB].GetName())
			{
				UE_LOG(LogAnalytics, Warning, TEXT("Duplicate Attributes %s Found For Event %s"), *AttributeName, *EventName);
			}
		}
	}
#endif
}
