// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/EnumRange.h"
#include "VirtualTextureEnum.generated.h"

/** Enumeration of the priority assigned to a given virtual texture producer. Must match EVTProducerPriority in RenderCore (they are duplicate because RenderCore cannot declare UENUMs) */
UENUM()
enum class EVTProducerPriority : uint8
{
	Lowest = 0,
	Lower,
	Low,
	BelowNormal,
	Normal,
	AboveNormal,
	High,
	Highest, 

	Count UMETA(Hidden)
};
static_assert(static_cast<uint8>(EVTProducerPriority::Count) == static_cast<uint8>(EVTProducerPriority::Count), "EVTProducerPriority is the UENUM counterpart to EVTProducerPriority");
ENUM_RANGE_BY_COUNT(EVTProducerPriority, EVTProducerPriority::Count);


/** Describes whether an invalidated VT area should be prioritized against others. Allows to improve reactiveness when invalidating a large number of pages */
UENUM()
enum class EVTInvalidatePriority : uint8
{
	Normal = 0,
	High,

	Count UMETA(Hidden)
};
static_assert(static_cast<uint8>(EVTInvalidatePriority::Count) == static_cast<uint8>(EVTInvalidatePriority::Count), "EVTInvalidatePriority is the UENUM counterpart to EVTInvalidatePriority");
ENUM_RANGE_BY_COUNT(EVTInvalidatePriority, EVTInvalidatePriority::Count);
