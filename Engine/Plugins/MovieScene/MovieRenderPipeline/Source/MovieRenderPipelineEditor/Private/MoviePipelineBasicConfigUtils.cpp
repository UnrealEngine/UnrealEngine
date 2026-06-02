// Copyright Epic Games, Inc. All Rights Reserved.

#include "MoviePipelineBasicConfigUtils.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "ContentBrowserModule.h"
#include "FileHelpers.h"
#include "Graph/MovieGraphConfig.h"
#include "IContentBrowserSingleton.h"
#include "Internationalization/Text.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "MoviePipelineBasicConfig.h"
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
	NewPackage->MarkAsFullyLoaded();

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

	TArray<UPackage*> PackagesToSave;
	PackagesToSave.Add(NewPackage);
	if (!UEditorLoadingAndSavingUtils::SavePackages(PackagesToSave, true))
	{
		return false;
	}

	FAssetRegistryModule::AssetCreated(SavedGraph);
	OutGraphConfig = SavedGraph;

	return true;
}
}
