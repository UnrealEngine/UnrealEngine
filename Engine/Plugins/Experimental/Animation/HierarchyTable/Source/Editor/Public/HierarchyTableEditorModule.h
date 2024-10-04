// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HierarchyTableTypeHandler.h"
#include "HierarchyTableType.h"
#include "Modules/ModuleInterface.h"

class FHierarchyTableEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	
	virtual void ShutdownModule() override;

	HIERARCHYTABLEEDITOR_API void RegisterTableType(const UScriptStruct* TableType, const UHierarchyTable_TableTypeHandler* Handler);

	HIERARCHYTABLEEDITOR_API void UnregisterTableType(const UScriptStruct* TableType);

	HIERARCHYTABLEEDITOR_API const UHierarchyTable_TableTypeHandler*  FindTableHandler(const UScriptStruct* TableType) const;

	HIERARCHYTABLEEDITOR_API void RegisterElementType(const UScriptStruct* ElementType, const UHierarchyTable_ElementTypeHandler* Handler);

	HIERARCHYTABLEEDITOR_API void UnregisterElementType(const UScriptStruct* ElementType);

	HIERARCHYTABLEEDITOR_API const UHierarchyTable_ElementTypeHandler* FindElementHandler(const UScriptStruct* ElementType) const;

private:
	TMap<const UScriptStruct*, const UHierarchyTable_TableTypeHandler*> TableHandlers;

	TMap<const UScriptStruct*, const UHierarchyTable_ElementTypeHandler*> ElementHandlers;
};