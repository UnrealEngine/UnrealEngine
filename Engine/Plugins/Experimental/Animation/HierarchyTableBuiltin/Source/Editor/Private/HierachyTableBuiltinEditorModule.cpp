// Copyright Epic Games, Inc. All Rights Reserved.

#include "HierarchyTableBuiltinEditorModule.h"
#include "TimeProfile/HierarchyTableTypeTime.h"
#include "TimeProfile/TimeProfileTypeHandler.h"
#include "MaskProfile/HierarchyTableTypeMask.h"
#include "MaskProfile/MaskProfileTypeHandler.h"
#include "Modules/ModuleManager.h"
#include "HierarchyTableEditorModule.h"
#include "SkeletonHierarchyTableType.h"
#include "SkeletonHierarchyTableTypeHandler.h"

void FHierarchyTableBuiltinEditorModule::StartupModule()
{
	FHierarchyTableEditorModule& HierarchyTableModule = FModuleManager::LoadModuleChecked<FHierarchyTableEditorModule>("HierarchyTableEditor");
	HierarchyTableModule.RegisterElementType(FHierarchyTable_ElementType_Mask::StaticStruct(), GetDefault<UHierarchyTable_ElementTypeHandler_Mask>());
	HierarchyTableModule.RegisterElementType(FHierarchyTable_ElementType_Time::StaticStruct(), GetDefault<UHierarchyTable_ElementTypeHandler_Time>());

	HierarchyTableModule.RegisterTableType(FHierarchyTable_TableType_Skeleton::StaticStruct(), GetDefault<UHierarchyTable_TableTypeHandler_Skeleton>());
}

void FHierarchyTableBuiltinEditorModule::ShutdownModule()
{
	if (FModuleManager::Get().IsModuleLoaded("HierarchyTableEditor"))
	{
		FHierarchyTableEditorModule& HierarchyTableModule = FModuleManager::GetModuleChecked<FHierarchyTableEditorModule>("HierarchyTableEditor");
		HierarchyTableModule.UnregisterElementType(FHierarchyTable_ElementType_Mask::StaticStruct());
		HierarchyTableModule.UnregisterElementType(FHierarchyTable_ElementType_Time::StaticStruct());

		HierarchyTableModule.UnregisterTableType(FHierarchyTable_TableType_Skeleton::StaticStruct());
	}
}

IMPLEMENT_MODULE(FHierarchyTableBuiltinEditorModule, HierarchyTableBuiltinEditor)
