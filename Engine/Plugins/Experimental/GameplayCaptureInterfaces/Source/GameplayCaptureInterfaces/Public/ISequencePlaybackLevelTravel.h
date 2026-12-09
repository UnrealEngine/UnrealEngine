// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Features/IModularFeature.h"
#include "UObject/NameTypes.h"

class UWorld;

/**
 * Modular feature: a game module supplies the client-travel URL for GameplayCaptureTools' "play sequence standalone"
 * mode (which loads the recorded level before playback). GameplayCaptureTools performs the travel itself; this only
 * contributes the game-specific destination URL (e.g. its playback game mode + options) and how to leave a match
 * before a travel, keeping the Engine plugin free of any game-specific travel knowledge.
 */
class ISequencePlaybackLevelTravel : public IModularFeature
{
public:
	virtual ~ISequencePlaybackLevelTravel() = default;

	/** Stable name used to register and look up this modular feature. */
	static FName GetFeatureName()
	{
		static const FName Name("SequencePlaybackLevelTravel");
		return Name;
	}

	/**
	 * Build the client-travel URL that loads SourceLevelPackageName ready for standalone sequence playback.
	 *
	 * @param SourceLevelPackageName  Destination level (long package name, e.g. "/Game/Maps/Foo").
	 * @return Travel URL (typically "<level>?game=...?SpectatorOnly=1"), or empty to travel straight to the level.
	 */
	virtual FString GetTravelURL(const FString& SourceLevelPackageName) const = 0;

	/**
	 * Leave the online match the client is in, ahead of a travel that replaces the world without going through the
	 * game's own leave flow (e.g. starting a replay from inside a match).
	 *
	 * @param World       World the client is currently playing in.
	 * @param OnComplete  Called once the match is left, or right away when there is nothing to leave.
	 */
	virtual void LeaveCurrentMatch(UWorld& World, const FSimpleDelegate& OnComplete) const = 0;
};
