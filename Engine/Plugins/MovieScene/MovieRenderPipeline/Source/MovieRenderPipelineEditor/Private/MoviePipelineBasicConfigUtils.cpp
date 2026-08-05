// Copyright Epic Games, Inc. All Rights Reserved.

#include "MoviePipelineBasicConfigUtils.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "ContentBrowserModule.h"
#include "FileHelpers.h"
#include "Graph/MovieGraphConfig.h"
#include "IContentBrowserSingleton.h"
#include "Internationalization/Text.h"
#include "Misc/MessageDialog.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "MoviePipelineBasicConfig.h"
#include "PackageTools.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace UE::MovieRenderPipelineEditor::Private
{
bool SaveBasicConfigAsGraphConfig(UMoviePipelineBasicConfig* InBasicConfig, UMovieGraphConfig*& OutGraphConfig)
{
	OutGraphConfig = nullptr;

	if (!InBasicConfig)
	{
		return false;
	}

	UMovieGraphConfig* GeneratedGraph = UMoviePipelineBasicConfig::GenerateGraph(InBasicConfig, GetTransientPackage());
	if (!GeneratedGraph)
	{
		return false;
	}

	// Show Save As dialog for the user to choose asset path/name.
	FSaveAssetDialogConfig SaveDialogConfig;
	SaveDialogConfig.DialogTitleOverride = NSLOCTEXT("MoviePipelineEditorBasicConfigUtils", "SaveAsGraph_DialogTitle", "Save As Movie Render Graph Config");
	SaveDialogConfig.DefaultPath = TEXT("/Game/");
	SaveDialogConfig.DefaultAssetName = TEXT("NewMovieRenderGraphConfig");
	SaveDialogConfig.AssetClassNames.Add(UMovieGraphConfig::StaticClass()->GetClassPathName());
	SaveDialogConfig.ExistingAssetPolicy = ESaveAssetDialogExistingAssetPolicy::AllowButWarn;

	const FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser");
	const FString SaveObjectPath = ContentBrowserModule.Get().CreateModalSaveAssetDialog(SaveDialogConfig);
	if (SaveObjectPath.IsEmpty())
	{
		return false;
	}

	const FString NewPackageName = FPackageName::ObjectPathToPackageName(SaveObjectPath);
	const FString NewAssetName = FPaths::GetBaseFilename(NewPackageName);

	UPackage* NewPackage = CreatePackage(*NewPackageName);
	const TArray<UPackage*> PackagesToSave = { NewPackage };

	// Force the target package fully loaded before the class check below, which only sees objects already in memory. An existing
	// package that is still on disk would otherwise pass that check and get silently overwritten by the save. For a package that
	// does not exist on disk this is also what marks it fully loaded, so it covers the new-asset case too.
	if (!UPackageTools::HandleFullyLoadingPackages(
		PackagesToSave, NSLOCTEXT("MoviePipelineEditorBasicConfigUtils", "SaveAsGraph_FullyLoadOperation", "Save Movie Render Graph Config")))
	{
		return false;
	}

	// StaticDuplicateObject() is fatal, not recoverable, when an object of an incompatible class already occupies the target path, so
	// refuse the save instead of reaching it. The dialog above validates against the asset registry, but duplication cares about every
	// object in memory, including objects that were never registered as assets.
	if (const UObject* ExistingObject = FindObject<UObject>(NewPackage, *NewAssetName))
	{
		if (!ExistingObject->GetClass()->IsChildOf(GeneratedGraph->GetClass()))
		{
			FMessageDialog::Open(EAppMsgType::Ok, FText::Format(
				NSLOCTEXT("MoviePipelineEditorBasicConfigUtils", "SaveAsGraph_IncompatibleExistingObject",
					"Cannot save the Movie Render Graph config to '{0}' because an object of type '{1}' already exists there. Choose a different name or location."),
				FText::FromString(SaveObjectPath), FText::FromName(ExistingObject->GetClass()->GetFName())));

			return false;
		}
	}

	// The runtime graph is authoritative here. Discard the duplicated editor graph so it is rebuilt from runtime data when opened.
	if (GeneratedGraph->PipelineEdGraph)
	{
		GeneratedGraph->PipelineEdGraph->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
		GeneratedGraph->PipelineEdGraph = nullptr;
	}

	UMovieGraphConfig* SavedGraph = Cast<UMovieGraphConfig>(
		StaticDuplicateObject(GeneratedGraph, NewPackage, FName(*NewAssetName)));
	if (!SavedGraph)
	{
		return false;
	}
	SavedGraph->SetFlags(RF_Public | RF_Transactional | RF_Standalone);
	SavedGraph->MarkPackageDirty();

	if (!UEditorLoadingAndSavingUtils::SavePackages(PackagesToSave, true))
	{
		return false;
	}

	FAssetRegistryModule::AssetCreated(SavedGraph);
	OutGraphConfig = SavedGraph;

	return true;
}
}
