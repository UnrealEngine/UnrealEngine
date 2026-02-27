// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PVPhyllotaxyHelper.generated.h"

UENUM(BlueprintType)
enum class EPhyllotaxyType : uint8
{
	Alternate UMETA(DisplayName = "Alternate"),
	Opposite UMETA(DisplayName = "Opposite"),
	Decussate UMETA(DisplayName = "Decussate"),
	Whorled UMETA(DisplayName = "Whorled"),
	Spiral UMETA(DisplayName = "Spiral")
};
 
UENUM(BlueprintType)
enum class EPhyllotaxyFormation : uint8
{
	Distichous UMETA(DisplayName = "Distichous"),
	Tristichous UMETA(DisplayName = "Tristichous"),
	Pentastichous UMETA(DisplayName = "Pentastichous"),
	Octastichous UMETA(DisplayName = "Octastichous"),
	Parastichous UMETA(DisplayName = "Parastichous")
};