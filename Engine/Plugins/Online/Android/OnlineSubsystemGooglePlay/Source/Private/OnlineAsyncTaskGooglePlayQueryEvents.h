// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "OnlineAsyncTaskManager.h"
#include "OnlineEventGooglePlayCommon.h"
#include "OnlineSubsystemGooglePlayPackage.h"

class FOnlineSubsystemGooglePlay;

/** Task object to keep track of reading back Play Games event counters.
 * Objects of this type are associated with a GooglePlayGamesWrapper method call that routes operations to the Java backend.
 * The GooglePlayGamesWrapper implementation will adapt and set the task result and mark the task as completed when the
 * Java operation is finished
 */
class FOnlineAsyncTaskGooglePlayQueryEvents : public FOnlineAsyncTaskBasic<FOnlineSubsystemGooglePlay>
{
public:
	/**
	 * @brief Construct a new FOnlineAsyncTaskGooglePlayQueryEvents object
	 *
	 * @param InSubsystem Owning subsystem
	 * @param PlayerId PlayerId to report in the delegate. Only data for local player can be received from GooglePlay
	 * @param InDelegate Delegate to invoke on task completion
	 */
	FOnlineAsyncTaskGooglePlayQueryEvents(
		FOnlineSubsystemGooglePlay* InSubsystem,
		const FUniqueNetIdPtr& PlayerId,
		const FOnQueryEventsGooglePlayCompleteDelegate& InDelegate);

	// FOnlineAsyncTask
	virtual void Tick() override;
	virtual void Finalize() override;
	virtual void TriggerDelegates() override;

	// FOnlineAsyncItem
	virtual FString ToString() const override { return TEXT("QueryEvents"); }

	// Set task result data. Accessed through GooglePlayGamesWrapper implementation
	void SetEventsData(TArray<FOnlineEventGooglePlay>&& InEventsData);
private:
	FUniqueNetIdPtr PlayerId;
	FOnQueryEventsGooglePlayCompleteDelegate Delegate;
	TArray<FOnlineEventGooglePlay> EventsData;
	bool bStarted = false;
};
