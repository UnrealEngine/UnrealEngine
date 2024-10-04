// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HierarchyTableTypeHandler.h"

#include "MaskProfileTypeHandler.generated.h"

UCLASS()
class UHierarchyTable_ElementTypeHandler_Mask final : public UHierarchyTable_ElementTypeHandler
{
	GENERATED_BODY()

public:
	FInstancedStruct GetDefaultEntry() const override;

	TArray<UScriptStruct*> GetColumns() const override;
};