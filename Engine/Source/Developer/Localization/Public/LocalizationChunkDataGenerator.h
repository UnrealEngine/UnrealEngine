// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/StringView.h"
#include "Templates/Function.h"
#include "HAL/Platform.h"
#include "LocalizationTargetTypes.h"
#include "Internationalization/TextLocalizationResource.h"
#include "UObject/NameTypes.h"

struct FManifestContext;

enum class EGenerateLocResFlags : uint8;

class FLocTextHelper;
class IPlugin;

namespace UE::LocalizationChunking
{
	/**
	 * Get the chunks that hold the GameFeatureData of the given plugin. The result is empty when no chunk holds
	 * that asset, or when its only chunk is InCatchAllChunkId. Use INDEX_NONE to keep the catch-all chunk in the
	 * result. Like any other package, it can be in more than one chunk.
	 */
	LOCALIZATION_API TArray<int32> FindGameFeatureDataChunks(const IPlugin& InPlugin, const TMap<int32, TSet<FName>>& InFilesPerChunk, const int32 InCatchAllChunkId);
}

/**
 * Implementation for splitting localization data into chunks when creating streaming install manifests.
 */
class FLocalizationChunkDataGenerator
{
public:
	/**
	 * @param InFilesPerChunk Map of every chunk ID being generated to the names of the files in that chunk. Asset text goes to the chunks that hold its package. Non-package text (eg, C++, INI, Verse) goes to the chunks that hold the GameFeatureData asset of its plugin. Text from plugins without a chunk goes to the catch-all chunk.
	 */
	LOCALIZATION_API FLocalizationChunkDataGenerator(const int32 InCatchAllChunkId, TArray<FChunkedLocalizationTarget> InLocalizationTargetsToChunk, TArray<FString> InAllCulturesToCook, const TMap<int32, TSet<FName>>& InFilesPerChunk);

	/**
	 * Set the test for the files that a chunk may get. GenerateChunkData does not write a chunk file that fails the test,
	 * and drops the text of that file. The primary output is not tested. Without a test, the generator writes every file.
	 */
	LOCALIZATION_API void SetAssignedFileFilter(TFunction<bool(const FString&)> InIsFileAssigned);

	/**
	 * Flag every target that has no text outside chunk 0 and the chunk that writes its primary output. A flagged
	 * target also has no asset text whose package no chunk holds. Its source data is then the same as its primary output.
	 * GenerateChunkData skips a flagged target. A target that failed to load fails the run. Call once before GenerateChunkData.
	 */
	LOCALIZATION_API void FilterSplitTargets();

	/** Produce the chunked LocRes/LocMeta files for a single chunk. Primary LocMeta output is postponed until FinalizeGeneratedChunks is called. */
	LOCALIZATION_API void GenerateChunkData(const int32 InChunkId, const TSet<FName>& InPackagesInChunk, TArray<FString>& OutChunkFilenames);

	/**
	 * Write each loc target's primary LocMeta, additionally specifying secondary chunks loc data was split across.
	 * Should be called only after all chunks have been generated: a target's primary LocMeta is constructed while processing its primary chunk - before we can identify which other chunks hold text for it.
	 *
	 * @return False if a split target's primary LocMeta is missing or failed to save, if a target failed to load, or if any chunk file failed to write.
	 */
	LOCALIZATION_API bool FinalizeGeneratedChunks();

private:
	/** Update CachedLocalizationTargetData if needed */
	void ConditionalCacheLocalizationTargetData();

	/**
	 * Get the chunks that hold the text in a manifest context. Asset text goes to the chunks that hold its package,
	 * and gets no chunk when no chunk holds the package. Asset text is text from a package that the chunk assignment
	 * holds, or from a path under a known content root. Other text goes to the chunks of the plugin that owns its
	 * source file, or to the catch-all chunk when no plugin owns the file.
	 */
	TConstArrayView<int32> GetContextChunks(const FManifestContext& InContext) const;

	/** The chunk ID that should be used as the catch-all chunk for any non-asset localized strings */
	int32 CatchAllChunkId;

	/** List of localization targets that should be chunked */
	TArray<FChunkedLocalizationTarget> LocalizationTargetsToChunk;

	/** Complete list of cultures to cook data for, including inferred parent cultures */
	TArray<FString> AllCulturesToCook;

	/** Test for the chunk files that the chunk assignment holds. Empty when the generator writes every file. */
	TFunction<bool(const FString&)> IsFileAssigned;

	/** True when a target fails to load, or when a LocMeta or LocRes fails to write. FinalizeGeneratedChunks then fails the run. */
	bool bHasErrors = false;

	struct FCachedLocalizationTargetData
	{
		FChunkedLocalizationTarget LocalizationTarget;
		/** Destination of this target's primary LocMeta, and the resource itself, required by FinalizeGeneratedChunks */
		FString PrimaryLocMetaPath;
		FTextLocalizationMetaDataResource PrimaryLocMeta;
		/** Chunks that hold text for this target in their own chunk files; written to the primary LocMeta's RelativeChunks */
		TArray<int32> RelativeChunks;
		TSharedPtr<FLocTextHelper> LocTextHelper;
		EGenerateLocResFlags GenerateLocResFlags = {};
		/** Set when the target needs no split, so GenerateChunkData passes over it */
		bool bSkipChunking = false;
	};
	/** Cached localization target data, to avoid redundant work for each chunk */
	TArray<FCachedLocalizationTargetData> CachedLocalizationTargetData;

	/** Chunks that hold each file, from the map given to the constructor */
	TMap<FName, TArray<int32, TInlineAllocator<2>>> FileToChunks;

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
