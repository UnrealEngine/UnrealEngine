// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"
#include "StructUtils/InstancedStruct.h"
#include "HierarchyTableType.h"
#include "IHierarchyTable.h"
#include "HierarchyTableTypeHandler.generated.h"

class UHierarchyTable;
class UScriptStruct;
class UToolMenu;
class SWidget;
class FMenuBuilder;
struct FSlateIcon;
struct FSlateColor;

UCLASS(Abstract)
class HIERARCHYTABLEEDITOR_API UHierarchyTable_TableTypeHandler : public UObject
{
	GENERATED_BODY()

public:
	void SetHierarchyTable(TObjectPtr<UHierarchyTable> InHierarchyTable) { HierarchyTable = InHierarchyTable; }

	virtual void InitialiseTable(const FInstancedStruct& TableType) const {}

	virtual bool FactoryConfigureProperties(FInstancedStruct& TableType) const { return false; }

	virtual void ExtendToolbar(UToolMenu* ToolMenu, IHierarchyTable& HierarchyTableView) const {}

	virtual void ExtendContextMenu(FMenuBuilder& MenuBuilder, IHierarchyTable& HierarchyTableView) const {}

	virtual FSlateIcon GetEntryIcon(const int32 EntryIndex) const;

	virtual FSlateColor GetEntryIconColor(const int32 EntryIndex) const;

	virtual void ConstructHierarchy() {};

	virtual bool CanRenameEntry(const int32 EntryIndex) const { return false; }
	virtual bool RenameEntry(const int32 EntryIndex, const FName NewName);

	virtual bool CanRemoveEntry(const int32 EntryIndex) const { return false; }
	virtual bool RemoveEntry(const int32 EntryIndex);

protected:
	TObjectPtr<UHierarchyTable> HierarchyTable;
};