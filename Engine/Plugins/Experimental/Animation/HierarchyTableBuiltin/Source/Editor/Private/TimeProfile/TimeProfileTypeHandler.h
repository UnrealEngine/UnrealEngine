// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HierarchyTableTypeHandler.h"

#include "TimeProfileTypeHandler.generated.h"

UCLASS()
class UHierarchyTable_ElementTypeHandler_Time final : public UHierarchyTable_ElementTypeHandler
{
	GENERATED_BODY()

public:
	FInstancedStruct GetDefaultEntry() const override;

	TArray<UScriptStruct*> GetColumns() const override;
};