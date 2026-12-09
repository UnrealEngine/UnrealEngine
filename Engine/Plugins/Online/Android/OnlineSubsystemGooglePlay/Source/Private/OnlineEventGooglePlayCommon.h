// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "OnlineSubsystemTypes.h"

// IOnlineEvents has no read-back method, so QueryEvents is a bespoke GooglePlay-only call. This delegate
// reports completion; results are read from the interface cache via GetCachedEvents (mirrors the achievements
// query pattern where the delegate carries only the player and success flag).
DECLARE_DELEGATE_TwoParams(FOnQueryEventsGooglePlayCompleteDelegate, const FUniqueNetId& /*PlayerId*/, bool /*bWasSuccessful*/);

// A single Play Games event read back through EventsClient.load. Play Games events are monotonic
// counters, so a value plus its locale-formatted string is all the data an event carries.
struct FOnlineEventGooglePlay
{
	// Event Id as shown in the Google Play Console
	FString EventId;
	// The Unreal event name mapped to this event in AndroidRuntimeSettings EventMap (the name passed to
	// TriggerEvent). Empty when the event has no mapping. Lets callers correlate read-back to what they wrote.
	FString UnrealName;
	// Display name
	FString Name;
	// Description text
	FString Description;
	// Current aggregated count for the player
	uint64 Value = 0;
	// Locale-formatted representation of Value
	FString FormattedValue;
	// Whether the event is visible to the player
	bool bVisible = true;
};
