// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetDefinition_NiagaraSystem.h"
#include "Diff/SNiagaraSystemDiff.h"
#include "NiagaraSystem.h"
#include "Toolkits/NiagaraSystemToolkit.h"
#include "NiagaraEditorStyle.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AssetDefinition_NiagaraSystem)

FLinearColor UAssetDefinition_NiagaraSystem::GetAssetColor() const
{
	return FNiagaraEditorStyle::Get().GetColor("NiagaraEditor.AssetColors.System");
}

EAssetCommandResult UAssetDefinition_NiagaraSystem::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	for (UNiagaraSystem* System : OpenArgs.LoadObjects<UNiagaraSystem>())
	{
		TSharedRef<FNiagaraSystemToolkit> NiagaraSystemToolkit = MakeShared<FNiagaraSystemToolkit>();
		NiagaraSystemToolkit->InitializeWithSystem(OpenArgs.GetToolkitMode(), OpenArgs.ToolkitHost, *System);
	}

	return EAssetCommandResult::Handled;
}

EAssetCommandResult UAssetDefinition_NiagaraSystem::PerformAssetDiff(const FAssetDiffArgs& DiffArgs) const
{
	UNiagaraSystem* OldSystem = Cast<UNiagaraSystem>(DiffArgs.OldAsset);
	UNiagaraSystem* NewSystem = Cast<UNiagaraSystem>(DiffArgs.NewAsset);
	if (OldSystem == nullptr || NewSystem == nullptr)
	{
		// An added or deleted revision has nothing to compare against, so fall back to the text diff.
		return Super::PerformAssetDiff(DiffArgs);
	}

	SNiagaraSystemDiff::OpenDiffWindow(*OldSystem, *NewSystem, DiffArgs.OldRevision, DiffArgs.NewRevision);
	return EAssetCommandResult::Handled;
}
