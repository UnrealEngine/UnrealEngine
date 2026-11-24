// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "UObject/ObjectMacros.h"
#include "AnimGenOfflineMovementSource.generated.h"

UENUM(BlueprintType)
enum class EAnimGenOfflineMovementSource : uint8
{
	GeneratedAnimation UMETA(DisplayName="Generated Animation"),
	Sequencer UMETA(DisplayName="Sequencer")
};
