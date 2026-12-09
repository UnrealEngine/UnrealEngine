// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"

#include "GameplayCaptureBindingPlayerNames.generated.h"

/**
 * Maps a recorded actor's Sequencer object-binding GUID to the player display name captured at record time.
 *
 * Added to the recorded ULevelSequence's UMovieScene as a decoration by the GameplayCapture recorder.
 * Standalone LevelSequence playback recovers a spawned actor's binding GUID via FMovieSceneSpawnableAnnotation
 * and looks the name up here to label the injected spectator PlayerState.
 */
UCLASS(MinimalAPI, DisplayName = "Gameplay Capture Binding Player Names")
class UGameplayCaptureBindingPlayerNames : public UObject
{
	GENERATED_BODY()

public:
	/** Sequencer object-binding GUID -> recorded player display name (APlayerState::GetPlayerName() at record time). */
	UPROPERTY()
	TMap<FGuid, FString> BindingGuidToPlayerName;
};
