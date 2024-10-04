// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HierarchyTableTypeHandler.h"

#include "SkeletonHierarchyTableTypeHandler.generated.h"

UCLASS()
class UHierarchyTable_TableTypeHandler_Skeleton final : public UHierarchyTable_TableTypeHandler
{
	GENERATED_BODY()

public:
	virtual TSharedPtr<FHierarchyTable_TableType> CreateTableType() const;

	virtual void InitialiseTable(const FInstancedStruct& TableType, TObjectPtr<UHierarchyTable> HierarchyTable) const;

	virtual bool FactoryConfigureProperties(FInstancedStruct& TableType) const override;

	virtual void ExtendToolbar(UToolMenu* ToolMenu, UHierarchyTable* HierarchyTable, const IHierarchyTableEditor* Editor) const override;

	virtual TSharedRef<SWidget> CreateLabelWidget(TObjectPtr<UHierarchyTable> HierarchyTable, const int32 EntryIndex) const;

private:
	void AddCurve(TObjectPtr<UHierarchyTable> HierarchyTable, const int32 ParentIndex, const FName Identifier) const;
	
	void AddAttribute(TObjectPtr<UHierarchyTable> HierarchyTable, const int32 ParentIndex, const FName Identifier) const;
};