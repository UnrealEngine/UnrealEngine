// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "FrameBasedMusicMap.h"
#include "Misc/MusicalTime.h"
#include "UObject/Interface.h"

#include "MusicEnvironmentClockSource.generated.h"

// This class does not need to be modified.
UINTERFACE(BlueprintType, meta = (CannotImplementInterfaceInBlueprint))
class MUSICENVIRONMENT_API UMusicEnvironmentClockSource : public UInterface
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
	virtual FMusicalTime GetMusicalTime() = 0;
	virtual int32 GetAbsoluteTickPosition() = 0;
	virtual FMusicalTime GetMusicalTimeWithSourceSpaceOffset(const FMusicalTime& Offset) = 0;
	virtual int32 GetAbsoluteTickPositionWithSourceSpaceOffset(const FMusicalTime& SourceOffset) = 0;
	virtual FMusicalTime Quantize(const FMusicalTime& MusicalTime, int32 QuantizationInterval, UFrameBasedMusicMap::EQuantizeDirection Direction = UFrameBasedMusicMap::EQuantizeDirection::Nearest) const = 0;
	virtual bool CanAuditionInEditor() const = 0;
};
