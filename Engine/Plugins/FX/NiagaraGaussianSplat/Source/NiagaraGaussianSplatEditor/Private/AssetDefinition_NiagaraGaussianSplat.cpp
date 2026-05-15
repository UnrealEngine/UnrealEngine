// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetDefinition_NiagaraGaussianSplat.h"
#include "Toolkit/NiagaraGaussianSplatToolkit.h"
#include "NiagaraEditorStyle.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AssetDefinition_NiagaraGaussianSplat)

#define LOCTEXT_NAMESPACE "UAssetDefinition_NiagaraGaussianSplat"

FLinearColor UAssetDefinition_NiagaraGaussianSplat::GetAssetColor() const
{
	return FNiagaraEditorStyle::Get().GetColor("NiagaraEditor.AssetColors.SimCache").ToFColor(true);
}

EAssetCommandResult UAssetDefinition_NiagaraGaussianSplat::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	for (UGaussianSplat* Asset : OpenArgs.LoadObjects<UGaussianSplat>())
	{
		const TSharedRef<FNiagaraGaussianSplatToolkit> NewToolkit(new FNiagaraGaussianSplatToolkit());
		NewToolkit->Initialize(OpenArgs.GetToolkitMode(), OpenArgs.ToolkitHost, Asset);
	}
	return EAssetCommandResult::Handled;
}

#undef LOCTEXT_NAMESPACE
