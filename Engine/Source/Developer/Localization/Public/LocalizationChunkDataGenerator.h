// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/StringView.h"
#include "HAL/Platform.h"
#include "LocalizationTargetTypes.h"
#include "Internationalization/TextLocalizationResource.h"
#include "UObject/NameTypes.h"

enum class EGenerateLocResFlags : uint8;

class FLocTextHelper;

/**
 * Implementation for splitting localization data into chunks when creating streaming install manifests.
 */
class FLocalizationChunkDataGenerator
{
public:
	/**
	 * @param InAllChunks Map of every chunk ID being generated to the names of the packages in that chunk. It is used to assign non-package text (eg, C++, INI, Verse) to the chunk of the plugin it belongs to, which is found via the plugin's GameFeatureData asset. Text from plugins without a chunk goes to the catch-all chunk.
	 */
	LOCALIZATION_API FLocalizationChunkDataGenerator(const int32 InCatchAllChunkId, TArray<FChunkedLocalizationTarget> InLocalizationTargetsToChunk, TArray<FString> InAllCulturesToCook, const TMap<int32, TSet<FName>>& InAllChunks = TMap<int32, TSet<FName>>());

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

	/**
	 * Tree of plugin directories, relative to the project root, keyed by path segment so that a source path can be matched to its deepest plugin directory in a single walk.
	 */
	struct FPluginChunkPathTree
	{
		/**
		 * Associate a plugin directory with the chunks its GameFeatureData was cooked into. A deeper directory takes precedence over a directory it is nested in.
		 *
		 * @return False if the directory was not added, because it is empty or has an empty path segment (eg, a leading or doubled slash).
		 */
		bool AddDirectory(FStringView InRelativeDirectory, TArray<int32> InChunkIds);

		/** Get the chunks of the deepest directory that contains InRelativePath (whose last segment is the file name), or an empty view if there is none or the path has an empty segment. The view is valid until the next AddDirectory. */
		TConstArrayView<int32> FindChunkIds(FStringView InRelativePath) const;

	private:
		struct FNode
		{
			/** Keyed by path segment. FString keys compare case-insensitively, matching how the paths are compared on disk. */
			TMap<FString, int32> Children;
			/** Usually a single chunk, but like any package the GameFeatureData can be in several */
			TArray<int32> ChunkIds;
		};
		TArray<FNode> Nodes = { FNode() };
	};

	/** Chunks of the plugins that were found in the cook, used to chunk non-package text */
	FPluginChunkPathTree PluginChunkPathTree;
};
