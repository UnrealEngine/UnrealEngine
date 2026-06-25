// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "HAL/Platform.h"
#include "Templates/SharedPointer.h"

enum class EGenerateLocResFlags : uint8;

class FLocTextHelper;
class FName;

/**
 * Implementation for splitting localization data into chunks when creating streaming install manifests.
 */
class FLocalizationChunkDataGenerator
{
public:
	LOCALIZATION_API FLocalizationChunkDataGenerator(const int32 InCatchAllChunkId, TArray<FString> InLocalizationTargetsToChunk, TArray<FString> InAllCulturesToCook);

	/** Produce the chunked LocRes/LocMeta files for a single chunk into the given staging localization roots. */
	LOCALIZATION_API void GenerateChunkData(const int32 InChunkId, const TSet<FName>& InPackagesInChunk, const FString& InLocalizationContentRoot, const FString& InLocalizationMetadataRoot, TArray<FString>& OutChunkFilenames);

private:
	/** Update CachedLocalizationTargetData if needed */
	void ConditionalCacheLocalizationTargetData();

	/** The chunk ID that should be used as the catch-all chunk for any non-asset localized strings */
	int32 CatchAllChunkId;

	/** List of localization targets that should be chunked */
	TArray<FString> LocalizationTargetsToChunk;

	/** Complete list of cultures to cook data for, including inferred parent cultures */
	TArray<FString> AllCulturesToCook;

	struct FCachedLocalizationTargetData
	{
		TSharedPtr<FLocTextHelper> LocTextHelper;
		EGenerateLocResFlags GenerateLocResFlags = {};
	};
	/** Cached localization target data, to avoid redundant work for each chunk */
	TArray<FCachedLocalizationTargetData> CachedLocalizationTargetData;

	/** Array of potential content roots, including plugins that aren't currently loaded */
	TArray<FString> AllPotentialContentRoots;

	/** Array of plugin content roots that should be mapped onto /Game during cook */
	TArray<FString> PluginContentRootsMappedToGameRoot;
};
