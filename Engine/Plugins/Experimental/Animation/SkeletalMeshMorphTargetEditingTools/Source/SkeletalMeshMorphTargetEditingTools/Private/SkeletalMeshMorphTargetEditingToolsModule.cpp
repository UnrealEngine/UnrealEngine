// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkeletalMeshMorphTargetEditingToolsModule.h"

#include "MorphTargetEditorTool.h"
#include "SkeletalMeshMorphTargetEditingToolsCommands.h"
#include "SkeletalMeshMorphTargetEditingToolsStyle.h"
#include "Features/IModularFeatures.h"
#include "Framework/Commands/Commands.h"

#define LOCTEXT_NAMESPACE "FSkeletalMeshMorphTargetEditingToolsModule"

void FSkeletalMeshMorphTargetEditingToolsModule::StartupModule()
{
	FSkeletalMeshMorphTargetEditingToolsStyle::Register();
	FSkeletalMeshMorphTargetEditingToolsCommands::Register();
	IModularFeatures::Get().RegisterModularFeature(ISkeletalMeshModelingModeToolExtension::GetModularFeatureName(), this);	

}

void FSkeletalMeshMorphTargetEditingToolsModule::ShutdownModule()
{
	IModularFeatures::Get().UnregisterModularFeature(ISkeletalMeshModelingModeToolExtension::GetModularFeatureName(), this);
	FSkeletalMeshMorphTargetEditingToolsCommands::Unregister();
	FSkeletalMeshMorphTargetEditingToolsStyle::Unregister();
}



void FSkeletalMeshMorphTargetEditingToolsModule::GetExtensionTools(const FExtensionToolQueryInfo& QueryInfo,
                                                                   TArray<FExtensionToolDescription>& OutTools)
{
	const FSkeletalMeshMorphTargetEditingToolsCommands& Commands = FSkeletalMeshMorphTargetEditingToolsCommands::Get();
	{
		FExtensionToolDescription ToolDesc;
		ToolDesc.ToolName = LOCTEXT("SkeletalMeshMorphTargetEditorTool", "Add/Edit Morph Target");
		ToolDesc.ToolCommand = Commands.BeginMorphTargetEditorTool;
		ToolDesc.ToolBuilder = NewObject<UMorphTargetEditorToolBuilder>();
		OutTools.Add(ToolDesc);
	}

	{
		FExtensionToolDescription ToolDesc;
		ToolDesc.ToolName = LOCTEXT("SkeletalMeshMorphTargetManagerTool", "Manange Morph Targets");
		ToolDesc.ToolCommand = Commands.BeginMorphTargetManagerTool;
		ToolDesc.ToolBuilder = NewObject<UMorphTargetManagerToolBuilder>();
		OutTools.Add(ToolDesc);
	}	
}

bool FSkeletalMeshMorphTargetEditingToolsModule::GetExtensionExtendedInfo(FModelingModeExtensionExtendedInfo& InfoOut)
{
	InfoOut.ExtensionCommand = FSkeletalMeshMorphTargetEditingToolsCommands::Get().BeginMorphTargetTool;
	
	return true;
}

#undef LOCTEXT_NAMESPACE
	
IMPLEMENT_MODULE(FSkeletalMeshMorphTargetEditingToolsModule, SkeletalMeshMorphTargetEditingTools)