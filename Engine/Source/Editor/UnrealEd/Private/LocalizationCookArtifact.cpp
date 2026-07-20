// Copyright Epic Games, Inc. All Rights Reserved.

#include "LocalizationCookArtifact.h"

#include "Algo/Unique.h"
#include "HAL/FileManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Logging/LogMacros.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Paths.h"
#include "Serialization/CompactBinaryWriter.h"
#include "UObject/ICookInfo.h"

#if WITH_EDITOR

DEFINE_LOG_CATEGORY_STATIC(LogLocalizationCookArtifact, Log, All);


FLocalizationCookArtifact::FLocalizationCookArtifact(const TArray<FString>& InAllCulturesToCook)
	: CulturesToCook(InAllCulturesToCook)
{
}

FString FLocalizationCookArtifact::GetArtifactName() const
{
	return TEXT("LocalizationCookArtifact");
}

void FLocalizationCookArtifact::StoreDataInOplog(UE::Cook::Artifact::FStoreDataInOplogContext& Context)
{
	FString WorkspaceRoot = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT(".."));
	FPaths::NormalizeDirectoryName(WorkspaceRoot);
	if (!WorkspaceRoot.EndsWith(TEXT("/")))
	{
		WorkspaceRoot += TEXT("/");
	}

	// Only scan the registered localization paths (the same set the runtime loads localization data from)
	// that are under the project directory, rather than recursively walking the entire project directory:
	// on large projects that walk takes minutes and only ever finds files inside these directories.
	FString ProjectDirFull = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	FPaths::NormalizeDirectoryName(ProjectDirFull);
	if (!ProjectDirFull.EndsWith(TEXT("/")))
	{
		ProjectDirFull += TEXT("/");
	}

	// Gather exactly the localization roots the runtime mounts: the game paths plus any additional paths
	// registered by plugins / game features. FTextLocalizationManager loads from this same set (see
	// FLocalizationResourceTextSource: GetGameLocalizationPaths for the Game flag + the
	// GatherAdditionalLocResPathsCallback broadcast for the Additional flag), so no hardcoded folder
	// assumptions are needed and custom-named or code-only-plugin targets are covered.
	TArray<FString> SearchDirs = FPaths::GetGameLocalizationPaths();
	FCoreDelegates::GatherAdditionalLocResPathsCallback.Broadcast(SearchDirs);

	TArray<FString> ScanRoots;
	ScanRoots.Reserve(SearchDirs.Num());
	for (FString& SearchDir : SearchDirs)
	{
		FString FullDir = FPaths::ConvertRelativePathToFull(SearchDir);
		FPaths::NormalizeDirectoryName(FullDir);
		if (!FullDir.StartsWith(ProjectDirFull, ESearchCase::IgnoreCase))
		{
			continue;
		}
		bool bCovered = ScanRoots.ContainsByPredicate([&FullDir](const FString& Root)
			{
				return FullDir.StartsWith(Root, ESearchCase::IgnoreCase)
					&& (FullDir.Len() == Root.Len() || FullDir[Root.Len()] == TEXT('/'));
			});
		if (!bCovered)
		{
			ScanRoots.Add(MoveTemp(FullDir));
		}
	}

	TArray<FString> LocFiles;
	TArray<FString> FoundFiles;
	for (const FString& ScanRoot : ScanRoots)
	{
		IFileManager::Get().FindFilesRecursive(FoundFiles, *ScanRoot, TEXT("*.locres"), true, false, false);
		IFileManager::Get().FindFilesRecursive(FoundFiles, *ScanRoot, TEXT("*.locmeta"), true, false, false);
	}

	LocFiles.Reserve(FoundFiles.Num());
	for (FString& FilePath : FoundFiles)
	{
		FPaths::NormalizeFilename(FilePath);
		FilePath = FPaths::ConvertRelativePathToFull(FilePath);
		if (FilePath.StartsWith(WorkspaceRoot, ESearchCase::IgnoreCase))
		{
			LocFiles.Add(FilePath.Mid(WorkspaceRoot.Len()));
		}
	}
	// Localization paths can overlap; sort for determinism and drop duplicates
	LocFiles.Sort();
	LocFiles.SetNum(Algo::Unique(LocFiles), EAllowShrinking::No);

	UE_LOG(LogLocalizationCookArtifact, Log, TEXT("Cook.Localization: found %d files."), LocFiles.Num());

	// ---- Write oplog op ----
	FCbWriter Writer;
	Writer.BeginObject();

	Writer.BeginArray("files");
	for (const FString& File : LocFiles)
	{
		Writer << File;
	}
	Writer.EndArray();
	Writer.BeginArray("cultures");
	for (const FString& Culture : CulturesToCook)
	{
		Writer << Culture;
	}
	Writer.EndArray();

	Writer.EndObject();
	Context.AppendOp(TEXT("Cook.Localization"), Writer.Save().AsObject());
}

#endif // WITH_EDITOR
