// Copyright Epic Games, Inc. All Rights Reserved.

#include "HierarchyEditorModule.h"

#include "HierarchyEditorCommands.h"
#include "HierarchyEditorStyle.h"

#define LOCTEXT_NAMESPACE "HierarchyEditor"

DEFINE_LOG_CATEGORY(LogHierarchyEditor)

void FHierarchyEditorModule::StartupModule()
{
    FHierarchyEditorStyle::Register();
	FHierarchyEditorCommands::Register();
}

void FHierarchyEditorModule::ShutdownModule()
{
	FHierarchyEditorCommands::Unregister();
    FHierarchyEditorStyle::Shutdown();
}

#undef LOCTEXT_NAMESPACE
    
IMPLEMENT_MODULE(FHierarchyEditorModule, HierarchyEditor)
