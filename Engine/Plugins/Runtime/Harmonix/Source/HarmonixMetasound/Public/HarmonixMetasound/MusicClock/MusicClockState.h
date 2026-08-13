// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "MusicClockState.generated.h"

UENUM(BlueprintType)
enum class EMusicClockState : uint8
{
	Stopped,
	Paused,
	Running,
};

/** How a clock's position jumped, when it did not advance contiguously. */
UENUM(BlueprintType)
enum class EMusicTimeDiscontinuityType : uint8
{
	Loop,
	Seek,
};
