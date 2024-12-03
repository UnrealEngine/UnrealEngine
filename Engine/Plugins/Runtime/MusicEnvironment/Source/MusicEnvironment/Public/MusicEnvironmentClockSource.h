// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/MusicalTime.h"
#include "UObject/Interface.h"

#include "MusicEnvironmentClockSource.generated.h"

// This class does not need to be modified.
UINTERFACE(BlueprintType, meta = (CannotImplementInterfaceInBlueprint))
class UMusicEnvironmentClockSource : public UInterface
{
	GENERATED_BODY()
};

/**
 * 
 */
class MUSICENVIRONMENT_API IMusicEnvironmentClockSource
{
	GENERATED_BODY()

public:
	virtual FMusicalTime GetMusicalTime() const = 0;
};
