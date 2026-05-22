// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFAnimTreeAssetDefinition.h"

#include "IWorkspaceEditorModule.h"
#include "Workspace/AnimNextWorkspaceFactory.h"
#include "Modules/ModuleManager.h"

EAssetCommandResult UAssetDefinition_UAFAnimTree::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	using namespace UE::Workspace;

	for (UE::UAF::UUAFAnimTree* Asset : OpenArgs.LoadObjects<UE::UAF::UUAFAnimTree>())
	{
		IWorkspaceEditorModule& WorkspaceEditorModule = FModuleManager::Get().LoadModuleChecked<IWorkspaceEditorModule>("WorkspaceEditor");
		WorkspaceEditorModule.OpenWorkspaceForObject(Asset, EOpenWorkspaceMethod::Default, UAnimNextWorkspaceFactory::StaticClass());
	}

	return EAssetCommandResult::Handled;
}