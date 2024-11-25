// Copyright Epic Games, Inc. All Rights Reserved.

#include "HierarchyTableAnimationEditorModule.h"
#include "TimeProfile/HierarchyTableTypeTime.h"
#include "MaskProfile/HierarchyTableTypeMask.h"
#include "Modules/ModuleManager.h"
#include "HierarchyTableEditorModule.h"
#include "SkeletonHierarchyTableType.h"
#include "SkeletonHierarchyTableTypeHandler.h"
#include "MaskProfile/MaskProfileColumn.h"
#include "TimeProfile/TimeProfileColumn.h"

void FHierarchyTableAnimationEditorModule::StartupModule()
{
	FHierarchyTableEditorModule& HierarchyTableModule = FModuleManager::LoadModuleChecked<FHierarchyTableEditorModule>("HierarchyTableEditor");
	
	HierarchyTableModule.RegisterTableType(FHierarchyTable_TableType_Skeleton::StaticStruct(), UHierarchyTable_TableTypeHandler_Skeleton::StaticClass());

	HierarchyTableModule.RegisterElementTypeEditorColumns(FHierarchyTable_ElementType_Mask::StaticStruct(),
		{
			MakeShared<FHierarchyTableColumn_Mask>(),
		});

	HierarchyTableModule.RegisterElementTypeEditorColumns(FHierarchyTable_ElementType_Time::StaticStruct(),
		{
			MakeShared<FHierarchyTableColumn_TimeProfile_StartTime>(),
			MakeShared<FHierarchyTableColumn_TimeProfile_EndTime>(),
			MakeShared<FHierarchyTableColumn_TimeProfile_TimeFactor>(),
			MakeShared<FHierarchyTableColumn_TimeProfile_Preview>(),
		});
}

void FHierarchyTableAnimationEditorModule::ShutdownModule()
{
	if (FModuleManager::Get().IsModuleLoaded("HierarchyTableEditor"))
	{
		FHierarchyTableEditorModule& HierarchyTableModule = FModuleManager::GetModuleChecked<FHierarchyTableEditorModule>("HierarchyTableEditor");
		HierarchyTableModule.UnregisterTableType(FHierarchyTable_TableType_Skeleton::StaticStruct());
		HierarchyTableModule.UnregisterElementTypeEditorColumns(FHierarchyTable_ElementType_Mask::StaticStruct());
		HierarchyTableModule.UnregisterElementTypeEditorColumns(FHierarchyTable_ElementType_Time::StaticStruct());
	}
}

IMPLEMENT_MODULE(FHierarchyTableAnimationEditorModule, HierarchyTableAnimationEditor)
