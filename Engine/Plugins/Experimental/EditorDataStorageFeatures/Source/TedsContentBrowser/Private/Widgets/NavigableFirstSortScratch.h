// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "UObject/ObjectMacros.h"

#include "NavigableFirstSortScratch.generated.h"

/** The values of one row cached by the sorter of SNavigableContentView before it sorts, so the comparisons read no column */
USTRUCT()
struct FNavigableFirstSortScratch
{
	GENERATED_BODY()

	/** True if the row matches the navigable conditions of the content source */
	bool bIsNavigable = false;

	/** The label of the row, or empty for a row without a label */
	FString Label;
};
