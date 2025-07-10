// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetDefinition_Material.h"
#include "MaterialEditorModule.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AssetDefinition_Material)

EAssetCommandResult UAssetDefinition_Material::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	for (UMaterial* Material : OpenArgs.LoadObjects<UMaterial>())
	{
		IMaterialEditorModule* MaterialEditorModule = &FModuleManager::LoadModuleChecked<IMaterialEditorModule>( "MaterialEditor" );
		MaterialEditorModule->CreateMaterialEditor(OpenArgs.GetToolkitMode(), OpenArgs.ToolkitHost, Material);
	}

	return EAssetCommandResult::Handled;
}
