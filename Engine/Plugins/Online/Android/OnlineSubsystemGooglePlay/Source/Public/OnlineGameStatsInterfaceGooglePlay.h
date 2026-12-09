// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "OnlineKeyValuePair.h"
#include "OnlineSubsystemGooglePlayPackage.h"

/**
 *	Google Play Game Stats binding (GameStatsClient). Records developer-defined events with typed properties and
 *	flushes them to Play Games. Property names and datatypes must match the schema defined in the Play Console;
 *	the client SDK is fire-and-forget and reports NO upload/validation result — mismatched events are dropped
 *	server-side and are only observable in the Play Console. Not a standard IOnline* interface; reached via
 *	FOnlineSubsystemGooglePlay::GetGameStatsGooglePlay().
 */
class FOnlineGameStatsGooglePlay
{
public:
	/**
	 * Constructor
	 *
	 * @param InSubsystem - A reference to the owning subsystem
	 */
	explicit FOnlineGameStatsGooglePlay(class FOnlineSubsystemGooglePlay* InSubsystem);

	/**
	 * Buffers a Game Stats event locally (uploaded later by RequestUpload or the SDK). Property values are mapped
	 * to the Play Games property types: any integer width -> long, float/double -> double, bool -> boolean,
	 * everything else -> string. Names/types must match the console schema or the event is dropped on upload.
	 *
	 * @param EventName the console event name
	 * @param Properties name -> typed value pairs
	 */
	void RecordEvent(const FString& EventName, const FOnlineKeyValuePairs<FString, FVariantData>& Properties);

	/** Flushes buffered Game Stats events to Play Games. Requires the player to be signed in. */
	void RequestUpload();

private:

	/** Reference to the main subsystem */
	class FOnlineSubsystemGooglePlay* Subsystem;
};

typedef TSharedPtr<FOnlineGameStatsGooglePlay, ESPMode::ThreadSafe> FOnlineGameStatsGooglePlayPtr;

class IOnlineSubsystem;

/**
 * Returns the Play Games Game Stats interface for Subsystem, or null when Subsystem is not the Google Play
 * subsystem. Lets game code reach Game Stats without including OnlineSubsystemGooglePlay.h, whose include chain is
 * module-private and does not resolve from other modules.
 */
ONLINESUBSYSTEMGOOGLEPLAY_API FOnlineGameStatsGooglePlayPtr GetGameStatsGooglePlayInterface(IOnlineSubsystem* Subsystem);
