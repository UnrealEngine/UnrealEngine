// Copyright Epic Games, Inc. All Rights Reserved.

#include "DefaultHierarchyTableTypeHandler.h"
#include "DefaultHierarchyTableType.h"
#include "HierarchyTable.h"
#include "HierarchyTableEditorModule.h"
#include "Modules/ModuleManager.h"

#define LOCTEXT_NAMESPACE "UHierarchyTable_TableTypeHandler_Default"

TSharedPtr<FHierarchyTable_TableType> UHierarchyTable_TableTypeHandler_Default::CreateTableType() const
{
	return MakeShared<FHierarchyTable_TableType_Default>();
}

void UHierarchyTable_TableTypeHandler_Default::InitialiseTable(const FInstancedStruct& TableType, TObjectPtr<UHierarchyTable> HierarchyTable) const
{
	// Do nothing, hierarchy is built manually
}

bool UHierarchyTable_TableTypeHandler_Default::FactoryConfigureProperties(FInstancedStruct& TableType) const
{
	return true;
}

#undef LOCTEXT_NAMESPACE