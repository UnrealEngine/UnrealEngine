// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Interfaces/OnlineEventsInterface.h"
#include "OnlineEventGooglePlayCommon.h"
#include "OnlineSubsystemGooglePlayPackage.h"

/**
 *	IOnlineEvents implementation for Google Play. Maps a game event name to a Google Play event id
 *	(via UAndroidRuntimeSettings::EventMap) and increments its counter through the Play Games EventsClient.
 */
class FOnlineEventsGooglePlay : public IOnlineEvents
{
private:

	/** Reference to the main subsystem */
	class FOnlineSubsystemGooglePlay* Subsystem;

	/** Asks the identity interface if this PlayerId refers to the local player. Google Play only acts on the local player. */
	bool IsLocalPlayer(const FUniqueNetId& PlayerId) const;

	/** Cached events retrieved from Google Play by the last successful QueryEvents() call. */
	TArray<FOnlineEventGooglePlay> CachedEvents;

	static TOptional<FString> GetGoogleEventIdFromUnrealEventName(const class UAndroidRuntimeSettings* Settings, const FString& EventName);
	static TOptional<FString> GetUnrealEventNameFromGoogleEventId(const class UAndroidRuntimeSettings* Settings, const FString& GoogleEventId);

PACKAGE_SCOPE:
	/** Clears the cache of Google events populated by a QueryEvents() call. */
	void ClearCache();

	/** Called from the query events task to fill in the cache. */
	void UpdateCache(TArray<FOnlineEventGooglePlay>&& Results);

public:

	//~ Begin IOnlineEvents Interface
	virtual bool TriggerEvent(const FUniqueNetId& PlayerId, const TCHAR* EventName, const FOnlineEventParms& Parms) override;
	virtual void SetPlayerSessionId(const FUniqueNetId& PlayerId, const FGuid& PlayerSessionId) override;
	//~ End IOnlineEvents Interface

	/**
	 * Reads back the local player's Play Games event counters. IOnlineEvents has no query method, so this is a
	 * GooglePlay-specific entry point reachable via FOnlineSubsystemGooglePlay::GetEventsGooglePlay(). Results land in
	 * the cache; read them with GetCachedEvents once the delegate fires.
	 *
	 * @param PlayerId the local player whose events to read
	 * @param Delegate delegate to execute when the read completes
	 */
	void QueryEvents(const FUniqueNetId& PlayerId, const FOnQueryEventsGooglePlayCompleteDelegate& Delegate = FOnQueryEventsGooglePlayCompleteDelegate());

	/** Returns the events cached by the last successful QueryEvents() call. NotFound if the cache is empty. */
	EOnlineCachedResult::Type GetCachedEvents(const FUniqueNetId& PlayerId, TArray<FOnlineEventGooglePlay>& OutEvents);

	/**
	 * Constructor
	 *
	 * @param InSubsystem - A reference to the owning subsystem
	 */
	explicit FOnlineEventsGooglePlay(class FOnlineSubsystemGooglePlay* InSubsystem);

	// IOnlineEvents declares no virtual destructor, so declare one here to delete safely through this type.
	virtual ~FOnlineEventsGooglePlay() = default;
};

typedef TSharedPtr<FOnlineEventsGooglePlay, ESPMode::ThreadSafe> FOnlineEventsGooglePlayPtr;
