// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkeletalMeshMorphTargetEditingToolsModule.h"

#include "MorphTargetVertexSculptTool.h"
#include "SkeletalMeshMorphTargetEditingToolsCommands.h"
#include "SkeletalMeshMorphTargetEditingToolsStyle.h"
#include "SkeletalMeshMorphTargetToolTarget.h"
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
		ToolDesc.ToolName = LOCTEXT("SkeletalMeshMorphTargetEditorTool", "Sculpt Morph Target");
		ToolDesc.ToolCommand = Commands.BeginMorphTargetEditorTool;
		ToolDesc.ToolBuilder = NewObject<UMorphTargetVertexSculptToolBuilder>();
		OutTools.Add(ToolDesc);
	}
}

bool FSkeletalMeshMorphTargetEditingToolsModule::GetExtensionExtendedInfo(FModelingModeExtensionExtendedInfo& InfoOut)
{
	InfoOut.ExtensionCommand = FSkeletalMeshMorphTargetEditingToolsCommands::Get().BeginMorphTargetTool;
	
	return true;
}

bool FSkeletalMeshMorphTargetEditingToolsModule::GetExtensionToolTargets(TArray<TSubclassOf<UToolTargetFactory>>& ToolTargetFactoriesOut)
{
	ToolTargetFactoriesOut.Add(USkeletalMeshMorphTargetToolTargetFactory::StaticClass());
	
	return true;
}


#undef LOCTEXT_NAMESPACE
	
IMPLEMENT_MODULE(FSkeletalMeshMorphTargetEditingToolsModule, SkeletalMeshMorphTargetEditingTools)