// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HierarchyTableTypeHandler.h"

#include "DefaultHierarchyTableTypeHandler.generated.h"

UCLASS()
class UHierarchyTable_TableTypeHandler_Default final : public UHierarchyTable_TableTypeHandler
{
	GENERATED_BODY()

public:
	virtual TSharedPtr<FHierarchyTable_TableType> CreateTableType() const;

	virtual void InitialiseTable(const FInstancedStruct& TableType, TObjectPtr<UHierarchyTable> HierarchyTable) const;

	virtual bool FactoryConfigureProperties(FInstancedStruct& TableType) const override;
};