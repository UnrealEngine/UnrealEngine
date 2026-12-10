// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationChunkAssignment.h"

#include "Algo/Transform.h"
#include "Containers/Set.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Interfaces/IPluginManager.h"
#include "Internationalization/Internationalization.h"
#include "LocalizationChunkDataGenerator.h"
#include "Logging/LogCategory.h"
#include "Logging/LogMacros.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Templates/UnrealTemplate.h"

DEFINE_LOG_CATEGORY_STATIC(LogLocalizationChunking, Log, All);

namespace UE::LocalizationChunking
{

static inline const TCHAR* ProjectPackagingConfigSection = TEXT("/Script/UnrealEd.ProjectPackagingSettings");

int32 ResolveContainerChunkId(const FString& ContainerName, const TMap<FString, int32>& NamedChunkNameToId)
{
	const int32 ChunkId = FPlatformMisc::GetPakchunkIndexFromPakFile(ContainerName, [&NamedChunkNameToId](FStringView NamedChunk)
	{
		if (const int32* FoundChunk = NamedChunkNameToId.Find(FString(NamedChunk)))
		{
			return *FoundChunk;
		}
		return static_cast<int32>(INDEX_NONE);
	});

	if (ChunkId == INDEX_NONE)
	{
		UE_LOGF(LogLocalizationChunking, Warning, "Could not resolve a chunk id for container '%ls'; skipping.", *ContainerName);
	}

	return ChunkId;
}

// A target without a LocMeta or any LocRes has no text to chunk, e.g. gather can exclude the plugin, and a sync that deletes the files of a target can leave its directory on disk
static bool HasLocalizationData(const FChunkedLocalizationTarget& Target)
{
	if (FPaths::FileExists(Target.SourceRoot / FString::Printf(TEXT("%s.locmeta"), *Target.TargetName)))
	{
		return true;
	}

	if (!FPaths::DirectoryExists(Target.SourceRoot))
	{
		return false;
	}

	// A target with LocRes files but no LocMeta is broken. Keep it, so that the generator logs an error for the missing LocMeta
	bool bHasLocRes = false;
	// Staging takes every LocRes under <SourceRoot>/<Culture> and <SourceRoot>/Platforms/<Platform>/<Culture>, so we search all levels for any LocRes.
	const bool bScanCompleted = IFileManager::Get().IterateDirectoryRecursively(*Target.SourceRoot, [&bHasLocRes](const TCHAR* Path, bool bIsDirectory)
	{
		bHasLocRes = !bIsDirectory && FPaths::GetExtension(Path) == TEXT("locres");
		// Stop at the first LocRes
		return !bHasLocRes;
	});
	// The scan fails when a directory disappears during the scan, or when opendir fails on Unix. Keep the target then, so that the generator reports the problem.
	// On Windows, a directory that cannot be listed counts as empty.
	return bHasLocRes || !bScanCompleted;
}

int32 GenerateLocalizationByChunk(const FString& OutputDir, const FString& MetadataDir, const FString& ProjectName, const TMap<FString, TArray<FName>>& FilesPerContainer, const TMap<FString, int32>& ContainerToChunk, const TMap<FString, int32>& NamedChunkNameToId, const FConfigFile& GameConfig)
{
	int32 CatchAllChunkId = 0;
	GameConfig.GetInt(ProjectPackagingConfigSection, TEXT("LocalizationTargetCatchAllChunkId"), CatchAllChunkId);

	bool bChunkPluginLocalizationTargets = false;
	GameConfig.GetBool(ProjectPackagingConfigSection, TEXT("bChunkPluginLocalizationTargets"), bChunkPluginLocalizationTargets);

	// Build the list of localization targets to chunk, applying the same blocklist filtering as the cook.
	TArray<FString> BlocklistLocalizationTargets;
	GameConfig.GetArray(TEXT("Staging"), TEXT("DisallowedLocalizationTargets"), BlocklistLocalizationTargets);

	TArray<FString> LocalizationTargetsToChunk;
	GameConfig.GetArray(ProjectPackagingConfigSection, TEXT("LocalizationTargetsToChunk"), LocalizationTargetsToChunk);
	if (BlocklistLocalizationTargets.Num() > 0)
	{
		LocalizationTargetsToChunk.RemoveAll([&BlocklistLocalizationTargets](const FString& InLocalizationTarget)
		{
			return BlocklistLocalizationTargets.Contains(InLocalizationTarget);
		});
	}

	const FString LocalizationContentRoot  = FPaths::Combine(OutputDir, ProjectName, TEXT("Content"),  TEXT("Localization"));
	const FString LocalizationMetadataRoot = FPaths::Combine(MetadataDir, TEXT("Localization"));

	// One pass over the chunk assignment builds the map from chunk to files and the flat set of assigned files.
	// The chunk of a container comes from the chunk assignment (ContainerChunkId), as in the C# chunk assigner.
	// The container name is only the fallback.
	TMap<int32, TSet<FName>> FilesPerChunk;
	TSet<FName> AssignedFiles;
	int32 UnresolvedContainers = 0;
	for (const TPair<FString, TArray<FName>>& Entry : FilesPerContainer)
	{
		const int32* AssignedChunkId = ContainerToChunk.Find(Entry.Key);
		const int32 ChunkId = AssignedChunkId ? *AssignedChunkId : ResolveContainerChunkId(Entry.Key, NamedChunkNameToId);
		if (ChunkId == INDEX_NONE)
		{
			++UnresolvedContainers;
		}
		else
		{
			// Merge containers that share a chunk id: pakchunkN and its optional, ondemand and named variants.
			// A later container then cannot stomp the LocRes an earlier one wrote for that id.
			TSet<FName>& Files = FilesPerChunk.FindOrAdd(ChunkId);
			Files.Reserve(Files.Num() + Entry.Value.Num());
			Files.Append(Entry.Value);
		}

		// The chunk assignment lists the files of every container it holds, loose files included.
		// It therefore holds every assigned file the run must match, including the files of an unresolved container.
		AssignedFiles.Append(Entry.Value);
	}

	// The generator writes only the chunks of the chunk assignment. When no container holds the catch-all chunk, its
	// text goes to chunk 0, and thus to the primary output of each target. The C# chunk assigner assigns no
	// catch-all output in that case either.
	if (CatchAllChunkId != 0 && !FilesPerChunk.Contains(CatchAllChunkId))
	{
		UE_LOGF(LogLocalizationChunking, Display, "No container holds the catch-all chunk %d. Its text goes to chunk 0.", CatchAllChunkId);
		CatchAllChunkId = 0;
	}

	// The pass of chunk 0 writes the primary output of a target whose GameFeatureData is in more than one chunk, and the text
	// of chunk 0. Thus chunk 0 always gets a pass, also when no container holds it.
	const int32 NumResolvedChunks = FilesPerChunk.Num();
	FilesPerChunk.FindOrAdd(0);

	TArray<FChunkedLocalizationTarget> Targets;
	Targets.Reserve(LocalizationTargetsToChunk.Num());
	Algo::Transform(LocalizationTargetsToChunk, Targets, [&LocalizationContentRoot, &LocalizationMetadataRoot](const FString& TargetName)
	{
		return FChunkedLocalizationTarget::MakeProjectTarget(TargetName, LocalizationContentRoot, LocalizationMetadataRoot);
	});
	const int32 NumProjectTargets = Targets.Num();

	// Select plugin localization targets. This step only decides if a target exists, not which chunk a string belongs to.
	if (!bChunkPluginLocalizationTargets)
	{
		UE_LOGF(LogLocalizationChunking, Display, "Plugin localization chunking is disabled, processing %d project target(s) only.", NumProjectTargets);
	}
	else
	{
		// A plugin's localization ships with its GameFeatureData, the entry point that loads the plugin. A plugin
		// with no GameFeatureData in any chunk keeps its localization unsplit, which also drops the plugins that
		// remap their content onto /Game.
		const FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
		int32 NumChunkedPlugins = 0;
		int32 NumTargetsWithoutSource = 0;

		for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetDiscoveredPlugins())
		{
			if (!Plugin->CanContainContent() || Plugin->GetDescriptor().LocalizationTargets.IsEmpty())
			{
				continue;
			}

			// The generator writes the chunk output beside the plugin. The runtime then derives the chunk paths from the primary path that the plugin mount provides.
			FString PluginRelativeDir = FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir());
			if (!FPaths::IsUnderDirectory(PluginRelativeDir, ProjectDir))
			{
				continue;
			}
			if (!FPaths::MakePathRelativeTo(PluginRelativeDir, *ProjectDir))
			{
				UE_LOGF(LogLocalizationChunking, Warning, "Plugin '%ls' is under the project, but its path can't be converted to relative. Skipping.", *Plugin->GetName());
				continue;
			}

			// The catch-all chunk can hold a GameFeatureData like any other chunk, so INDEX_NONE keeps it in the result
			const TArray<int32> GameFeatureDataChunks = FindGameFeatureDataChunks(*Plugin, FilesPerChunk, INDEX_NONE);
			if (GameFeatureDataChunks.IsEmpty())
			{
				continue;
			}

			const FString PluginContentDestRoot = FPaths::Combine(OutputDir, ProjectName, PluginRelativeDir, TEXT("Content"), TEXT("Localization"));

			// Keep the debug manifest and archives of each plugin apart. Multiple plugins can have a localization target with the same name:
			// - a plugin that a template produced keeps the name of the template's target.
			// - a shared root would give those targets one directory, and the last plugin would overwrite the output of the others.

			// It's safer keying on the plugin name, which is unique and short.
			// The full relative directory would mirror the depth of the plugin tree, and it can pass the Windows path limit.
			const FString PluginMetadataDestRoot = FPaths::Combine(LocalizationMetadataRoot, TEXT("Plugins"), Plugin->GetName());

			bool bPluginHasChunkedTarget = false;
			for (const FLocalizationTargetDescriptor& LocTargetDesc : Plugin->GetDescriptor().LocalizationTargets)
			{
				if (LocTargetDesc.LoadingPolicy != ELocalizationTargetDescriptorLoadingPolicy::Always
					&& LocTargetDesc.LoadingPolicy != ELocalizationTargetDescriptorLoadingPolicy::Game)
				{
					continue;
				}

				if (BlocklistLocalizationTargets.Contains(LocTargetDesc.Name))
				{
					continue;
				}

				FChunkedLocalizationTarget PluginTarget = FChunkedLocalizationTarget::MakePluginTarget(LocTargetDesc.Name, Plugin->GetContentDir(), PluginContentDestRoot, PluginMetadataDestRoot);

				if (!HasLocalizationData(PluginTarget))
				{
					++NumTargetsWithoutSource;
					continue;
				}

				// Each chunk that holds the GameFeatureData stages the primary output, so the plugin finds it next to any copy
				PluginTarget.PrimaryChunks = GameFeatureDataChunks;
				Targets.Add(MoveTemp(PluginTarget));
				bPluginHasChunkedTarget = true;
			}

			if (bPluginHasChunkedTarget)
			{
				++NumChunkedPlugins;
			}
		}

		UE_LOGF(LogLocalizationChunking, Display, "Chunking %d plugin localization target(s) from %d plugin(s), alongside %d project target(s). %d plugin target(s) skipped (no localization data found).",
			Targets.Num() - NumProjectTargets, NumChunkedPlugins, NumProjectTargets, NumTargetsWithoutSource);
	}

	if (Targets.IsEmpty())
	{
		UE_LOGF(LogLocalizationChunking, Display, "No localization targets set for chunking. Skipping.");
		return 0;
	}

	// Discover which cultures to process. Allow explicit override via -COOKCULTURES=en+fr+de+...
	TArray<FString> CookCultures;
	FString CulturesOverride;
	if (FParse::Value(FCommandLine::Get(), TEXT("COOKCULTURES="), CulturesOverride))
	{
		CulturesOverride.ParseIntoArray(CookCultures, TEXT("+"), true);
	}
	else
	{
		GameConfig.GetArray(ProjectPackagingConfigSection, TEXT("CulturesToStage"), CookCultures);
	}
	TArray<FString> AllCulturesToCook(CookCultures);
	for (const FString& CultureName : CookCultures)
	{
		const TArray<FString> PrioritizedCultureNames = FInternationalization::Get().GetPrioritizedCultureNames(CultureName);
		for (const FString& PrioritizedCultureName : PrioritizedCultureNames)
		{
			AllCulturesToCook.AddUnique(PrioritizedCultureName);
		}
	}
	AllCulturesToCook.Sort();
	if (AllCulturesToCook.IsEmpty())
	{
		UE_LOGF(LogLocalizationChunking, Warning, "No cultures discovered for localization chunking; skipping");
		return 0;
	}

	// The trailing separator makes MakePathRelativeTo treat the output directory as a directory, not as a file in its parent
	const FString OutputPrefix = OutputDir / TEXT("");
	TArray<FString> UnassignedFiles;

	FLocalizationChunkDataGenerator Generator(CatchAllChunkId, MoveTemp(Targets), MoveTemp(AllCulturesToCook), FilesPerChunk);
	// A chunk file that the C# chunk assigner did not assign has no container. The generator drops its text.
	Generator.SetAssignedFileFilter([&OutputPrefix, &AssignedFiles](const FString& InFilename)
	{
		FString StagedPath = InFilename;
		if (!FPaths::MakePathRelativeTo(StagedPath, *OutputPrefix))
		{
			return false;
		}
		const FName StagedName(*StagedPath, FNAME_Find);
		return !StagedName.IsNone() && AssignedFiles.Contains(StagedName);
	});
	Generator.FilterSplitTargets();
	for (const TPair<int32, TSet<FName>>& Entry : FilesPerChunk)
	{
		TArray<FString> OutFiles;
		Generator.GenerateChunkData(Entry.Key, Entry.Value, OutFiles);

		// Staging puts an unassigned generated file in the default chunk. For an encrypted chunk's text
		// that ships it as plain text, so fail instead.
		for (FString& OutFile : OutFiles)
		{
			FString StagedPath = MoveTemp(OutFile);
			// A path that does not relativize cannot be matched against the assigned files, so report it too.
			if (!FPaths::MakePathRelativeTo(StagedPath, *OutputPrefix) || !AssignedFiles.Contains(FName(*StagedPath)))
			{
				UnassignedFiles.Add(MoveTemp(StagedPath));
			}
		}
	}

	// Every chunk has been generated, so each target's primary LocMeta can now declare the chunks it was split across
	const bool bAllTargetsSucceed = Generator.FinalizeGeneratedChunks();

	if (!UnassignedFiles.IsEmpty())
	{
		UnassignedFiles.Sort();
		for (const FString& UnassignedFile : UnassignedFiles)
		{
			UE_LOGF(LogLocalizationChunking, Error, "Generated localization file is not in the chunk assignment: %ls", *UnassignedFile);
		}
		// Staging puts a file with no chunk assignment in the default chunk, so an encrypted chunk's text
		// would ship there as plain text.
		UE_LOGF(LogLocalizationChunking, Error, "%d generated localization file(s) have no chunk assignment.", UnassignedFiles.Num());
	}

	if (!bAllTargetsSucceed)
	{
		// Chunked localization data that isn't listed in any primary locmeta can never be found at runtime
		UE_LOGF(LogLocalizationChunking, Error, "One or more localization targets failed to load, to write a chunk file, or to write the primary LocMeta that lists their chunks.");
	}

	UE_LOGF(LogLocalizationChunking, Display, "GenerateLocalizationByChunk complete: %d container(s) resolved to %d chunk id(s). %d container(s) skipped.",
		FilesPerContainer.Num() - UnresolvedContainers, NumResolvedChunks, UnresolvedContainers);

	// An unresolved container does not fail the run, because it produces no file either.
	return bAllTargetsSucceed && UnassignedFiles.IsEmpty() ? 0 : 1;
}

} // namespace UE::LocalizationChunking
