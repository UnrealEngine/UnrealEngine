// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HierarchyTableType.h"

#include "HierarchyTableTypeMask.generated.h"

USTRUCT()
struct FHierarchyTable_ElementType_Mask final : public FHierarchyTable_ElementType
{
	GENERATED_BODY()

	FHierarchyTable_ElementType_Mask()
		: Value(0.0f)
	{
	}

	UPROPERTY()
	float Value;
};