// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HierarchyTableTypeHandler.h"

#include "SkeletonHierarchyTableTypeHandler.generated.h"

UCLASS()
class UHierarchyTable_TableTypeHandler_Skeleton final : public UHierarchyTable_TableTypeHandler
{
	GENERATED_BODY()

public:
	virtual void ConstructHierarchy();

	virtual bool FactoryConfigureProperties(FInstancedStruct& TableType) const override;

	virtual void ExtendToolbar(UToolMenu* ToolMenu, const IHierarchyTableEditor* Editor) const override;

	virtual TSharedRef<SWidget> CreateLabelWidget(const int32 EntryIndex) const;

private:
	void AddCurve(const int32 ParentIndex, const FName Identifier) const;
	
	void AddAttribute(const int32 ParentIndex, const FName Identifier) const;
};