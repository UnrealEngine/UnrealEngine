// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetDefinition_CineAsset.h"
#include "CineAsset.h"

#include "Editor.h"
#include "FileHelpers.h"

#define LOCTEXT_NAMESPACE "AssetTypeActions"

DEFINE_LOG_CATEGORY_STATIC(LogCineAssetDefinition, Log, All)

FText UAssetDefinition_CineAsset::GetAssetDisplayName() const
{
	return LOCTEXT("AssetTypeActions_CineAsset", "Cine Asset");
}

TSoftClassPtr<> UAssetDefinition_CineAsset::GetAssetClass() const
{
	return UCineAsset::StaticClass();
}

FLinearColor UAssetDefinition_CineAsset::GetAssetColor() const
{
	return FColor(172, 35, 85);
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_CineAsset::GetAssetCategories() const
{
	static const FAssetCategoryPath Categories[] = { EAssetCategoryPaths::Cinematics };
	return Categories;
}

EAssetCommandResult UAssetDefinition_CineAsset::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	return Super::OpenAssets(OpenArgs);
}

TArray<FAssetData> UAssetDefinition_CineAsset::PrepareToActivateAssets(const FAssetActivateArgs& ActivateArgs) const
{
	TArray<FAssetData> AssetsToOpen;

	// We only support opening one cine asset at a time
	if (ActivateArgs.Assets.Num() == 1)
	{
		const FAssetData& CineAssetData = ActivateArgs.Assets[0];
		AssetsToOpen.Add(CineAssetData);

		if (UCineAsset* CineAsset = Cast<UCineAsset>(CineAssetData.GetAsset()))
		{
			if (CineAsset->Level.IsValid())
			{
				if (UWorld* WorldToOpen = Cast<UWorld>(CineAsset->Level.TryLoad()))
				{
					UWorld* CurrentWorld = GEditor->GetEditorWorldContext().World();
					if (CurrentWorld != WorldToOpen)
					{
						// Prompt the user to save their unsaved changes to the current level before loading the level associated with this asset
						constexpr bool bPromptUserToSave = true;
						constexpr bool bSaveMapPackages = true;
						constexpr bool bSaveContentPackages = false;
						if (FEditorFileUtils::SaveDirtyPackages(bPromptUserToSave, bSaveMapPackages, bSaveContentPackages))
						{
							if (!WorldToOpen->GetPackage()->HasAnyPackageFlags(PKG_NewlyCreated))
							{
								const FString FileToOpen = FPackageName::LongPackageNameToFilename(WorldToOpen->GetOutermost()->GetName(), FPackageName::GetMapPackageExtension());
								const bool bLoadAsTemplate = false;
								const bool bShowProgress = true;
								FEditorFileUtils::LoadMap(FileToOpen, bLoadAsTemplate, bShowProgress);
							}
						}
						else
						{
							// If the user canceled out of the prompt to save the current level, then do not try to open the cine asset
							AssetsToOpen.Empty();
						}
					}
				}
				else
				{
					UE_LOG(LogCineAssetDefinition, Error, TEXT("Failed to load %s while opening %s"), *CineAsset->Level.ToString(), *CineAsset->GetFName().ToString());
				}
			}
		}
	}

	return AssetsToOpen;
}

#undef LOCTEXT_NAMESPACE
