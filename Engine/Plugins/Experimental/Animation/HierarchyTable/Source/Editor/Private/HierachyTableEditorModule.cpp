// Copyright Epic Games, Inc. All Rights Reserved.

#include "HierarchyTableEditorModule.h"
#include "Modules/ModuleManager.h"
#include "DefaultHierarchyTableType.h"
#include "DefaultHierarchyTableTypeHandler.h"

void FHierarchyTableEditorModule::StartupModule()
{
	RegisterTableType(FHierarchyTable_TableType_Default::StaticStruct(), GetDefault<UHierarchyTable_TableTypeHandler_Default>());
}

void FHierarchyTableEditorModule::ShutdownModule()
{
	UnregisterTableType(FHierarchyTable_TableType_Default::StaticStruct());
}

void FHierarchyTableEditorModule::RegisterTableType(const UScriptStruct* TableType, const UHierarchyTable_TableTypeHandler* Handler)
{
	TableHandlers.Add(TableType, Handler);
}

void FHierarchyTableEditorModule::UnregisterTableType(const UScriptStruct* TableType)
{
	TableHandlers.Remove(TableType);
}

const UHierarchyTable_TableTypeHandler* FHierarchyTableEditorModule::FindTableHandler(const UScriptStruct* TableType) const
{
	const UHierarchyTable_TableTypeHandler* const* Result = TableHandlers.Find(TableType);
	if (Result)
	{
		return *Result;
	}
	return nullptr;
}

void FHierarchyTableEditorModule::RegisterElementType(const UScriptStruct* ElementType, const UHierarchyTable_ElementTypeHandler* Handler)
{
	ElementHandlers.Add(ElementType, Handler);
}

void FHierarchyTableEditorModule::UnregisterElementType(const UScriptStruct* ElementType)
{
	ElementHandlers.Remove(ElementType);
}

const UHierarchyTable_ElementTypeHandler* FHierarchyTableEditorModule::FindElementHandler(const UScriptStruct* ElementType) const
{
	const UHierarchyTable_ElementTypeHandler* const* Result = ElementHandlers.Find(ElementType);
	if (Result)
	{
		return *Result;
	}
	return nullptr;
}

IMPLEMENT_MODULE(FHierarchyTableEditorModule, HierarchyTableEditor)
