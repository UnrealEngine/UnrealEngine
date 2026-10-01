// Copyright Epic Games, Inc. All Rights Reserved.

#include "LocalizationChunkAssignment.h"

#include "Algo/Transform.h"
#include "Containers/Set.h"
#include "HAL/PlatformMisc.h"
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

int32 GenerateLocalizationByChunk(const FString& CookOutputDir, const FString& ProjectName, const TMap<FString, TArray<FName>>& ChunkPackages, const TMap<FString, int32>& NamedChunkNameToId, const FConfigFile& GameConfig)
{
	int32 CatchAllChunkId = 0;
	GameConfig.GetInt(ProjectPackagingConfigSection, TEXT("LocalizationTargetCatchAllChunkId"), CatchAllChunkId);

	// Build the list of localization targets to chunk, applying the same blocklist filtering as the cook
	TArray<FString> LocalizationTargetsToChunk;
	GameConfig.GetArray(ProjectPackagingConfigSection, TEXT("LocalizationTargetsToChunk"), LocalizationTargetsToChunk);
	{
		TArray<FString> BlocklistLocalizationTargets;
		GameConfig.GetArray(TEXT("Staging"), TEXT("DisallowedLocalizationTargets"), BlocklistLocalizationTargets);
		if (BlocklistLocalizationTargets.Num() > 0)
		{
			LocalizationTargetsToChunk.RemoveAll([&BlocklistLocalizationTargets](const FString& InLocalizationTarget)
			{
				return BlocklistLocalizationTargets.Contains(InLocalizationTarget);
			});
		}
	}
	if (LocalizationTargetsToChunk.IsEmpty())
	{
		UE_LOGF(LogLocalizationChunking, Display, "No localization targets to chunk; skipping GenerateLocalizationByChunk");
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

	const FString LocalizationContentRoot  = FPaths::Combine(CookOutputDir, ProjectName, TEXT("Content"),  TEXT("Localization"));
	const FString LocalizationMetadataRoot = FPaths::Combine(CookOutputDir, ProjectName, TEXT("Metadata"), TEXT("Localization"));

	// Only project targets are chunked for the moment; plugin-owned targets will be added later
	TArray<FChunkedLocalizationTarget> Targets;
	Targets.Reserve(LocalizationTargetsToChunk.Num());
	Algo::Transform(LocalizationTargetsToChunk, Targets, [&LocalizationContentRoot, &LocalizationMetadataRoot](const FString& TargetName)
	{
		return FChunkedLocalizationTarget::MakeProjectTarget(TargetName, LocalizationContentRoot, LocalizationMetadataRoot);
	});

	FLocalizationChunkDataGenerator Generator(CatchAllChunkId, MoveTemp(Targets), MoveTemp(AllCulturesToCook));
	// Containers sharing a chunk id (pakchunkN alongside its optional/ondemand/named variants) are merged first,
	// so a later container cannot stomp the LocRes an earlier one generated for that id.
	TMap<int32, TArray<FName>> ChunkIntegerToPackages;
	int32 UnresolvedContainers = 0;
	for (const TPair<FString, TArray<FName>>& Entry : ChunkPackages)
	{
		const int32 ChunkId = ResolveContainerChunkId(Entry.Key, NamedChunkNameToId);
		if (ChunkId == INDEX_NONE)
		{
			++UnresolvedContainers;
			continue;
		}
		TArray<FName>& Packages = ChunkIntegerToPackages.FindOrAdd(ChunkId);
		Packages.Reserve(Packages.Num() + Entry.Value.Num());
		Packages.Append(Entry.Value);
	}
	for (const TPair<int32, TArray<FName>>& Entry : ChunkIntegerToPackages)
	{
		const int32 ChunkId = Entry.Key;
		const TSet<FName> PackageSet(Entry.Value);
		TArray<FString> OutFiles;
		Generator.GenerateChunkData(ChunkId, PackageSet, OutFiles);
	}

	// Every chunk has been generated, so each target's primary LocMeta can now declare the chunks it was split across
	const bool bAllTargetsSucceed = Generator.FinalizeGeneratedChunks();

	UE_LOGF(LogLocalizationChunking, Display, "GenerateLocalizationByChunk complete: %d container(s) resolved to %d chunk id(s); %d container(s) skipped",
		ChunkPackages.Num() - UnresolvedContainers, ChunkIntegerToPackages.Num(), UnresolvedContainers);

	if (!bAllTargetsSucceed)
	{
		// Chunked localization data that isn't listed in any primary locmeta can never be found at runtime
		UE_LOGF(LogLocalizationChunking, Error, "GenerateLocalizationByChunk failed: one or more localization targets could not declare the chunks they were split across.");
		return 1;
	}

	// Do not fail the execution if there were any unresolved chunks
	return 0;
}

} // namespace UE::LocalizationChunking
