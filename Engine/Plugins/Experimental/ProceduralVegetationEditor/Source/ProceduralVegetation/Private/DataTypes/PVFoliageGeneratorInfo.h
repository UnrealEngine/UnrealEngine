// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "PVFoliageGeneratorInfo.generated.h"

UENUM()
enum class EPVFoliageGeneratorAlignment : uint8
{
	None,
	Position,
	PositionAndYaw,
	PositionAndYawPitch
};

/** One mesh a Foliage Generator produces, named after the pins that feed it and carry it away. */
USTRUCT()
struct FPVFoliageGeneratorInfo
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Info", meta = (PCG_NotOverridable, MaxLength = 64, Tooltip = "Name for this entry, also used as the label of its input and output pins on the node.\n\nFilled in automatically, and can be renamed to something more descriptive."))
	FName Name;

	UPROPERTY(EditAnywhere, Category = "Info", meta = (PCG_NotOverridable, Tooltip = "Where the generated mesh sits relative to its own origin.\n\nNot applied yet."))
	EPVFoliageGeneratorAlignment Alignment = EPVFoliageGeneratorAlignment::None;

	UPROPERTY(EditAnywhere, Category = "Info", meta = (PCG_NotOverridable, EditCondition = "Alignment != EPVFoliageGeneratorAlignment::None", EditConditionHides, Tooltip = "Align on the skeleton's first point instead of the computed root.\n\nNot applied yet."))
	bool bFirstPointAlignment = false;
};
