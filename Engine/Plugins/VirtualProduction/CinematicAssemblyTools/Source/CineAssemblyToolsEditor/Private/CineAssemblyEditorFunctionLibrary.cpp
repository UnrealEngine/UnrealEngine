// Copyright Epic Games, Inc. All Rights Reserved.

#include "CineAssemblyEditorFunctionLibrary.h"

#include "CineAssembly.h"
#include "Editor.h"
#include "FileHelpers.h"
#include "Subsystems/AssetEditorSubsystem.h"

void UCineAssemblyEditorFunctionLibrary::OpenAssembly(UCineAssembly* CineAssembly, bool bOpenAssociatedLevel, FCineAssemblyLevelSaveOptions SaveOptions)
{
	if (bOpenAssociatedLevel)
	{
		OpenAssociatedLevel(CineAssembly, SaveOptions);
	}

	GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAssets({ CineAssembly });
}

bool UCineAssemblyEditorFunctionLibrary::OpenAssociatedLevel(UCineAssembly* CineAssembly, FCineAssemblyLevelSaveOptions SaveOptions)
{
	if (!CineAssembly)
	{
		return false;
	}

	if (CineAssembly->Level.IsValid() && !CineAssembly->bIsDataOnly)
	{
		// Load the level associated with the input assembly
		if (UWorld* WorldToOpen = Cast<UWorld>(CineAssembly->Level.TryLoad()))
		{
			if (SaveOptions.bSaveCurrentLevel)
			{
				// Save the currently open level before opening the associated level (if they differ)
				UWorld* CurrentWorld = GEditor->GetEditorWorldContext().World();
				if (CurrentWorld != WorldToOpen)
				{
					constexpr bool bSaveMapPackages = true;
					constexpr bool bSaveContentPackages = false;
					if (!FEditorFileUtils::SaveDirtyPackages(SaveOptions.bPromptForUnsavedChanges, bSaveMapPackages, bSaveContentPackages))
					{
						// If the user was prompted to save but cancelled, then do not proceed with opening the level
						return false;
					}
				}
			}

			// Open the associated level
			if (!WorldToOpen->GetPackage()->HasAnyPackageFlags(PKG_NewlyCreated))
			{
				const FString FileToOpen = FPackageName::LongPackageNameToFilename(WorldToOpen->GetOutermost()->GetName(), FPackageName::GetMapPackageExtension());

				const bool bLoadAsTemplate = false;
				const bool bShowProgress = true;
				FEditorFileUtils::LoadMap(FileToOpen, bLoadAsTemplate, bShowProgress);
			}
		}
	}

	return true;
}
