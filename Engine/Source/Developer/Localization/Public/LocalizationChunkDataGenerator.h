// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Set.h"
#include "HAL/Platform.h"
#include "LocalizationTargetTypes.h"
#include "Internationalization/TextLocalizationResource.h"

enum class EGenerateLocResFlags : uint8;

class FLocTextHelper;
class FName;

/**
 * Implementation for splitting localization data into chunks when creating streaming install manifests.
 */
class FLocalizationChunkDataGenerator
{
public:
	LOCALIZATION_API FLocalizationChunkDataGenerator(const int32 InCatchAllChunkId, TArray<FChunkedLocalizationTarget> InLocalizationTargetsToChunk, TArray<FString> InAllCulturesToCook);

	/** Produce the chunked LocRes/LocMeta files for a single chunk. Primary LocMeta output is postponed until FinalizeGeneratedChunks is called. */
	LOCALIZATION_API void GenerateChunkData(const int32 InChunkId, const TSet<FName>& InPackagesInChunk, TArray<FString>& OutChunkFilenames);

	/**
	 * Write each loc target's primary LocMeta, additionally specifying secondary chunks loc data was split across.
	 * Should be called only after all chunks have been generated: a target's primary LocMeta is constructed while processing its primary chunk - before we can identify which other chunks hold text for it.
	 *
	 * @return False if a split target's primary LocMeta is missing or failed to save.
	 */
	LOCALIZATION_API bool FinalizeGeneratedChunks();

private:
	/** Update CachedLocalizationTargetData if needed */
	void ConditionalCacheLocalizationTargetData();

	/** The chunk ID that should be used as the catch-all chunk for any non-asset localized strings */
	int32 CatchAllChunkId;

	/** List of localization targets that should be chunked */
	TArray<FChunkedLocalizationTarget> LocalizationTargetsToChunk;

	/** Complete list of cultures to cook data for, including inferred parent cultures */
	TArray<FString> AllCulturesToCook;

	struct FCachedLocalizationTargetData
	{
		FChunkedLocalizationTarget LocalizationTarget;
		/** Destination of this target's primary LocMeta, and the resource itself, required by FinalizeGeneratedChunks */
		FString PrimaryLocMetaPath;
		FTextLocalizationMetaDataResource PrimaryLocMeta;
		/** Chunks other than the primary one that hold text for this target; written to the primary LocMeta's RelativeChunks */
		TArray<int32> RelativeChunks;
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
