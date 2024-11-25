// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HierarchyTableTypeHandler.h"
#include "HierarchyTableType.h"
#include "Modules/ModuleInterface.h"
#include "HierarchyTable.h"

struct IHierarchyTableColumn;

class FHierarchyTableEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	
	virtual void ShutdownModule() override;

	HIERARCHYTABLEEDITOR_API void RegisterTableType(const UScriptStruct* TableType, const UClass* Handler);

	HIERARCHYTABLEEDITOR_API void UnregisterTableType(const UScriptStruct* TableType);

	HIERARCHYTABLEEDITOR_API const TObjectPtr<UHierarchyTable_TableTypeHandler> CreateTableHandler(const TObjectPtr<UHierarchyTable> HierarchyTable);

	HIERARCHYTABLEEDITOR_API const TObjectPtr<UHierarchyTable_TableTypeHandler> CreateTableHandler(const TObjectPtr<const UScriptStruct> TableType);

	HIERARCHYTABLEEDITOR_API void RegisterElementTypeEditorColumns(const UScriptStruct* ElementType, const TArray<TSharedPtr<IHierarchyTableColumn>> Columns);

	HIERARCHYTABLEEDITOR_API void UnregisterElementTypeEditorColumns(const UScriptStruct* ElementType);

	TArray<TSharedPtr<IHierarchyTableColumn>> GetElementTypeEditorColumns(const TObjectPtr<const UHierarchyTable> HierarchyTable);

private:
	TMap<const UScriptStruct*, const UClass*> TableHandlers;

	TMap<TObjectPtr<const UScriptStruct>, TArray<TSharedPtr<IHierarchyTableColumn>>> EditorColumns;
};