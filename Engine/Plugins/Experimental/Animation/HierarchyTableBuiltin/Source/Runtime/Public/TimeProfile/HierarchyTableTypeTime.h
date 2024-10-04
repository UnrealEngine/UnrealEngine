// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HierarchyTableType.h"

#include "HierarchyTableTypeTime.generated.h"

USTRUCT()
struct FHierarchyTable_ElementType_Time final : public FHierarchyTable_ElementType
{
	GENERATED_BODY()

	FHierarchyTable_ElementType_Time()
		: StartTime(0.0f)
		, EndTime(0.0f)
		, TimeFactor(0.0f)
	{
	}

	UPROPERTY()
	float StartTime;

	UPROPERTY()
	float EndTime;

	UPROPERTY()
	float TimeFactor;
};