// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

/**
 * PSO Precache request priority
 */
enum class EPSOPrecachePriority : uint8
{
	Low = 0,
	Medium,
	High,
	Highest,
	Critical,
	Num,
	NotSet = Num,
};
