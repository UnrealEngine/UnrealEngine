// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"
#include "StructUtils/InstancedStruct.h"
#include "HierarchyTableType.h"
#include "HierarchyTableTypeHandler.generated.h"

class UHierarchyTable;
class UScriptStruct;
class UToolMenu;
class SWidget;
class IHierarchyTableEditor;

UCLASS(Abstract)
class HIERARCHYTABLEEDITOR_API UHierarchyTable_TableTypeHandler : public UObject
{
	GENERATED_BODY()

public:
	virtual TSharedPtr<FHierarchyTable_TableType> CreateTableType() const { return nullptr; }

	virtual void InitialiseTable(const FInstancedStruct& TableType, TObjectPtr<UHierarchyTable> HierarchyTable) const {}

	virtual bool FactoryConfigureProperties(FInstancedStruct& TableType) const { return false; }

	//virtual int32 AddEntry(TObjectPtr<UHierarchyTable> HierarchyTable, const int32 ParentIndex) const { return false; }

	virtual void ExtendToolbar(UToolMenu* ToolMenu, UHierarchyTable* HierarchyTable, const IHierarchyTableEditor* Editor) const {}

	virtual TSharedRef<SWidget> CreateLabelWidget(TObjectPtr<UHierarchyTable> HierarchyTable, const int32 EntryIndex) const;
};

UCLASS(Abstract)
class HIERARCHYTABLEEDITOR_API UHierarchyTable_ElementTypeHandler : public UObject
{
	GENERATED_BODY()

public:
	virtual FInstancedStruct GetDefaultEntry() const { return FInstancedStruct(); }

	virtual TArray<UScriptStruct*> GetColumns() const { return {}; }
};