// Copyright Epic Games, Inc. All Rights Reserved.

#include "TimeProfile/TimeProfileTypeHandler.h"
#include "TimeProfile/HierarchyTableTypeTime.h"
#include "TimeProfile/TimeProfileProxyColumn.h"

FInstancedStruct UHierarchyTable_ElementTypeHandler_Time::GetDefaultEntry() const
{
	FInstancedStruct NewEntry;
	NewEntry.InitializeAs(FHierarchyTable_ElementType_Time::StaticStruct());
	FHierarchyTable_ElementType_Time& NewEntryRef = NewEntry.GetMutable<FHierarchyTable_ElementType_Time>();
	NewEntryRef.StartTime = 0.0f;
	NewEntryRef.EndTime = 1.0f;
	NewEntryRef.TimeFactor = 1.0f;

	return NewEntry;
}

TArray<UScriptStruct*> UHierarchyTable_ElementTypeHandler_Time::GetColumns() const
{
	return { FHierarchyTableTimeColumn_StartTime::StaticStruct(), FHierarchyTableTimeColumn_EndTime::StaticStruct(), FHierarchyTableTimeColumn_TimeFactor::StaticStruct() };
}