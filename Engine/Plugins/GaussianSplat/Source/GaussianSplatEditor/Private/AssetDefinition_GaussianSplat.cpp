// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetDefinition_GaussianSplat.h"
#include "GaussianSplatEditorModule.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AssetDefinition_GaussianSplat)

EAssetCommandResult UAssetDefinition_GaussianSplat::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	const FGaussianSplatEditorModule::FOpenToolkit& OnOpenToolkit =
		FModuleManager::GetModuleChecked<FGaussianSplatEditorModule>(TEXT("GaussianSplatEditor")).OnOpenToolkit;

	if (!OnOpenToolkit.IsBound())
	{
		// Fall back to the generic property editor.
		return Super::OpenAssets(OpenArgs);
	}

	for (UGaussianSplat* Asset : OpenArgs.LoadObjects<UGaussianSplat>())
	{
		OnOpenToolkit.Execute(OpenArgs.GetToolkitMode(), OpenArgs.ToolkitHost, Asset);
	}
	return EAssetCommandResult::Handled;
}
