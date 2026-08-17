// Copyright Epic Games, Inc. All Rights Reserved.

#include "LocalizationChunkAssignment.h"

#include "Containers/Set.h"
#include "Internationalization/Internationalization.h"
#include "LocalizationChunkDataGenerator.h"
#include "Logging/LogCategory.h"
#include "Logging/LogMacros.h"
#include "Misc/Char.h"
#include "Misc/CommandLine.h"
#include "Misc/CString.h"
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
	// RightChop(8) below assumes an 8-char "pakchunk" prefix; reject a non-prefixed name explicitly rather
	// than silently truncating it into a bogus lookup key.
	if (!ContainerName.StartsWith(TEXT("pakchunk")))
	{
		UE_LOGF(LogLocalizationChunking, Warning, "Container '%ls' is not 'pakchunk'-prefixed; cannot resolve a chunk id.", *ContainerName);
		return INDEX_NONE;
	}

	const FString Identifier = ContainerName.RightChop(8); // strip "pakchunk" prefix
	if (Identifier.Len() > 0 && FChar::IsDigit(Identifier[0]))
	{
		return FCString::Atoi(*Identifier);
	}
	if (const int32* Found = NamedChunkNameToId.Find(Identifier))
	{
		return *Found;
	}
	for (const TCHAR* Marker : { TEXT("ondemand"), TEXT("optional") })
	{
		if (Identifier.EndsWith(Marker))
		{
			if (const int32* Found = NamedChunkNameToId.Find(Identifier.LeftChop(FCString::Strlen(Marker))))
			{
				return *Found;
			}
		}
	}
	UE_LOGF(LogLocalizationChunking, Warning, "Could not resolve a chunk id for container '%ls'; skipping.", *ContainerName);
	return INDEX_NONE;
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

	FLocalizationChunkDataGenerator Generator(CatchAllChunkId, MoveTemp(LocalizationTargetsToChunk), MoveTemp(AllCulturesToCook));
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
		Generator.GenerateChunkData(ChunkId, PackageSet, LocalizationContentRoot, LocalizationMetadataRoot, OutFiles);
	}

	UE_LOGF(LogLocalizationChunking, Display, "GenerateLocalizationByChunk complete: %d container(s) resolved to %d chunk id(s); %d container(s) skipped",
		ChunkPackages.Num() - UnresolvedContainers, ChunkIntegerToPackages.Num(), UnresolvedContainers);
	// Do not fail the execution if there were any unresolved chunks
	return 0;
}

} // namespace UE::LocalizationChunking
