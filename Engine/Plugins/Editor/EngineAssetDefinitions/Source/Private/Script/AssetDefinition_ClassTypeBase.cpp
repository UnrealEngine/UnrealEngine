// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Script/AssetDefinition_ClassTypeBase.h"
#include "IClassTypeActions.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AssetDefinition_ClassTypeBase)

#define LOCTEXT_NAMESPACE "AssetTypeActions"

TSharedPtr<SWidget> UAssetDefinition_ClassTypeBase::GetThumbnailOverlay(const FAssetData& AssetData) const
{
	TSharedPtr<IClassTypeActions> ClassTypeActions = GetClassTypeActions(AssetData).Pin();
	if (ClassTypeActions.IsValid())
	{
		return ClassTypeActions->GetThumbnailOverlay(AssetData);
	}

	return nullptr;
}

void UAssetDefinition_ClassTypeBase::OpenAssetsWithClassTypeActions(const FAssetOpenArgs& OpenArgs, TArray<FAssetData>& OutUnhandledAssets) const
{
	// Group the selection by whichever native root's IClassTypeActions each asset resolves to for multi-open support
	TMap<TSharedPtr<IClassTypeActions>, TArray<FAssetData>> AssetsByClassTypeActions;

	// Map assets to registered IClassTypeActions
	for (const FAssetData& Asset : OpenArgs.Assets)
	{
		const TSharedPtr<IClassTypeActions> ClassTypeActions = GetClassTypeActions(Asset).Pin();
		if (!ClassTypeActions)
		{
			OutUnhandledAssets.Add(Asset);
			continue;
		}

		AssetsByClassTypeActions.FindOrAdd(ClassTypeActions).Add(Asset);
	}

	// Delegate to IClassTypeActions OpenAssets overrides
	for (TPair<TSharedPtr<IClassTypeActions>, TArray<FAssetData>>& Pair : AssetsByClassTypeActions)
	{
		FAssetOpenArgs GroupArgs = OpenArgs;
		GroupArgs.Assets = Pair.Value;

		if (Pair.Key->OpenAssets(GroupArgs) == EAssetCommandResult::Unhandled)
		{
			OutUnhandledAssets.Append(Pair.Value);
		}
	}
}

EAssetCommandResult UAssetDefinition_ClassTypeBase::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	TArray<FAssetData> UnhandledAssets;
	OpenAssetsWithClassTypeActions(OpenArgs, UnhandledAssets);
	if (UnhandledAssets.Num() == OpenArgs.Assets.Num())
	{
		// No assets were claimed by IClassTypeAction implementations so forward all to the default behavior
		return Super::OpenAssets(OpenArgs);
	}

	// Send assets not yet handled through the default behavior
	if (UnhandledAssets.Num() > 0)
	{
		FAssetOpenArgs UnhandledArgs = OpenArgs;
		UnhandledArgs.Assets = UnhandledAssets;
		Super::OpenAssets(UnhandledArgs);
	}

	return EAssetCommandResult::Handled;
}

#undef LOCTEXT_NAMESPACE
