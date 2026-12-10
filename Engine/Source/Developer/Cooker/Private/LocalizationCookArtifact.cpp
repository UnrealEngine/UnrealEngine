// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationCookArtifact.h"

#include "Algo/Unique.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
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

	// Scan only the localization roots under the project directory. A recursive walk of the whole project
	// directory takes minutes on a large project, and it finds nothing outside these roots.
	FString ProjectDirFull = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	FPaths::NormalizeDirectoryName(ProjectDirFull);
	if (!ProjectDirFull.EndsWith(TEXT("/")))
	{
		ProjectDirFull += TEXT("/");
	}

	// Gather the project's own localization roots, then every root that a plugin declares.
	//
	// The gather delegate alone is not enough. It reports a plugin only when that plugin's localization
	// data is mounted. Every GameFeature plugin is ExplicitlyLoaded, so a cook mounts almost none of them.
	// The cook must declare every target that ships, so this reads the plugin descriptors directly.
	// The delegate still runs, because a source that is not a plugin can also register a root.
	TArray<FString> SearchDirs = FPaths::GetGameLocalizationPaths();
	FCoreDelegates::GatherAdditionalLocResPathsCallback.Broadcast(SearchDirs);

	int32 NumPluginLocRoots = 0;
	for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetDiscoveredPlugins())
	{
		// A disabled plugin ins't cooked or staged, so its localization data shouldn't be processed
		if (!Plugin->IsEnabled())
		{
			continue;
		}

		const FString PluginLocDir = Plugin->GetContentDir() / TEXT("Localization");
		for (const FLocalizationTargetDescriptor& LocTargetDesc : Plugin->GetDescriptor().LocalizationTargets)
		{
			// Test the loading policy directly instead of checking LocTargetDesc.ShouldLoadLocalizationTarget()
			if (LocTargetDesc.LoadingPolicy == ELocalizationTargetDescriptorLoadingPolicy::Always
				|| LocTargetDesc.LoadingPolicy == ELocalizationTargetDescriptorLoadingPolicy::Game)
			{
				SearchDirs.Add(PluginLocDir / LocTargetDesc.Name);
				++NumPluginLocRoots;
			}
		}
	}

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

	UE_LOGF(LogLocalizationCookArtifact, Log, "Cook.Localization: found %d files across %d scan root(s). Plugin roots: %d.", LocFiles.Num(), ScanRoots.Num(), NumPluginLocRoots);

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
