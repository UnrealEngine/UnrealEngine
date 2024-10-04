// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaskProfile/MaskProfileTypeHandler.h"
#include "MaskProfile/HierarchyTableTypeMask.h"
#include "MaskProfile/MaskProfileProxyColumn.h"

FInstancedStruct UHierarchyTable_ElementTypeHandler_Mask::GetDefaultEntry() const
{
	FInstancedStruct NewEntry;
	NewEntry.InitializeAs(FHierarchyTable_ElementType_Mask::StaticStruct());
	FHierarchyTable_ElementType_Mask& NewEntryRef = NewEntry.GetMutable<FHierarchyTable_ElementType_Mask>();
	NewEntryRef.Value = 1.0f;

	return NewEntry;
}

TArray<UScriptStruct*> UHierarchyTable_ElementTypeHandler_Mask::GetColumns() const
{
	return { FHierarchyTableMaskColumn_Value::StaticStruct() };
}