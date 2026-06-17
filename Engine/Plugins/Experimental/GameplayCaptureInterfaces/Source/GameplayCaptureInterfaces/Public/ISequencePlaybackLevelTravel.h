// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Features/IModularFeature.h"
#include "UObject/NameTypes.h"

/**
 * Modular feature: a game module supplies the client-travel URL for GameplayCaptureTools' "play sequence standalone"
 * mode (which loads the recorded level before playback). GameplayCaptureTools performs the travel itself; this only
 * contributes the game-specific destination URL (e.g. its playback game mode + options), keeping the Engine plugin
 * free of any game-specific travel knowledge.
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
};
