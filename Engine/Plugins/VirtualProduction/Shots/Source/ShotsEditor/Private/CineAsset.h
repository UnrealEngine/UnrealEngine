// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LevelSequence.h"

#include "CineAsset.generated.h"

/** 
 * A cinematic building block that associates a level sequence with a level
 */
UCLASS()
class UCineAsset : public ULevelSequence
{
	GENERATED_BODY()

public:
	UCineAsset() = default;

	UPROPERTY(EditAnywhere, Category = "Default", meta = (AllowedClasses = "/Script/Engine.World"))
	FSoftObjectPath Level;
};
