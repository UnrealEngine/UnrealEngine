// Copyright Epic Games, Inc. All Rights Reserved.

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

EAssetCommandResult UAssetDefinition_ClassTypeBase::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	// Group the selection by whichever native root's IClassTypeActions each asset resolves to for multi-open support
	TMap<TSharedPtr<IClassTypeActions>, TArray<FAssetData>> AssetsByClassTypeActions;
	TArray<FAssetData> UnhandledAssets;

	// Map assets to registered IClassTypeActions
	for (const FAssetData& Asset : OpenArgs.Assets)
	{
		const TSharedPtr<IClassTypeActions> ClassTypeActions = GetClassTypeActions(Asset).Pin();
		if (!ClassTypeActions)
		{
			UnhandledAssets.Add(Asset);
			continue;
		}

		AssetsByClassTypeActions.FindOrAdd(ClassTypeActions).Add(Asset);
	}

	EAssetCommandResult Result = EAssetCommandResult::Unhandled;

	// Delegate to IClassTypeActions OpenAssets overrides
	for (TPair<TSharedPtr<IClassTypeActions>, TArray<FAssetData>>& Pair : AssetsByClassTypeActions)
	{
		FAssetOpenArgs GroupArgs = OpenArgs;
		GroupArgs.Assets = Pair.Value;

		if (Pair.Key->OpenAssets(GroupArgs) != EAssetCommandResult::Unhandled)
		{
			Result = EAssetCommandResult::Handled;
		}
		else
		{
			UnhandledAssets.Append(Pair.Value);
		}
	}

	// Fallback to default asset open behavior
	if (UnhandledAssets.Num() > 0)
	{
		FAssetOpenArgs UnhandledArgs = OpenArgs;
		UnhandledArgs.Assets = UnhandledAssets;

		if (Super::OpenAssets(UnhandledArgs) != EAssetCommandResult::Unhandled)
		{
			Result = EAssetCommandResult::Handled;
		}
	}

	return Result;
}

#undef LOCTEXT_NAMESPACE
