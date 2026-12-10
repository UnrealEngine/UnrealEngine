// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/StringFwd.h"

/**
 * Helper class to track localization targets that are split across pak chunks.
 *
 * Each loc target declares, in its own primary LocMeta, the chunks it is additionally split across
 * (@see FTextLocalizationMetaDataResource::RelativeChunks). That declaration is what allows a mounting chunk to
 * be resolved to its targets by lookup instead of by probing the filesystem.
 *
 * @note Not thread safe. All access is expected to be serialised by the caller.
 */
class FLocChunkRegistry
{
public:
	/** Register the chunk has been mounted and may therefore carry chunked LocRes data. */
	void RegisterMountedChunk(const int32 InChunkId);

	/** Check if any registered target defines localization data in this chunk. */
	bool HasChunkTargets(const int32 InChunkId) const
	{
		return ChunkIdToTargetPaths.Contains(InChunkId);
	}

	/** Output the per-chunk target paths this chunk carries that are not loaded yet and whose data is complete. */
	void GetChunkTargetPathsToLoad(const int32 InChunkId, TArray<FString>& OutChunkTargetPathsToLoad) const;

	/** Check if this target is already registered. */
	bool IsTargetRegistered(const FString& InPrimaryTargetPath) const
	{
		return RegisteredTargets.Contains(NormalizeTargetPath(InPrimaryTargetPath));
	}

	/** Register chunks and compiled cultures that a primary LocMeta defines, and output any of those chunks that are already mounted and ready to be loaded. */
	void RegisterChunkedTarget(const FString& InPrimaryTargetPath, TConstArrayView<int32> InRelativeChunks, TArray<FString> InCompiledCultures, TArray<FString>* OutChunkedTargetPathsToLoad = nullptr);

	/**
	 * Read the primary LocMeta file of every specified target and register them.
	 *
	 * Used only for project targets, whose primary LocMeta should be loaded manually. Plugin targets are registered from the LocMeta their mount already read via RegisterChunkedTarget.
	 */
	void RegisterTargetsFromPaths(TConstArrayView<FString> InPrimaryTargetPaths);

	/** Unregister a target completely, so that a target that mounts again could be loaded again. Plugins unmount and remount routinely, and the loaded state must not outlive the unmount. */
	void UnregisterChunkedTarget(const FString& InPrimaryTargetPath);

	/** Get every declared per-chunk target path whose chunk is mounted and whose data is ready to be loaded - a set that a full refresh (eg, a culture change) must re-sweep. */
	void GetMountedChunkTargetPaths(TArray<FString>& OutChunkedTargetPaths) const;

	/** Record which of the specified chunk's targets yielded data, so sibling containers do not reload them. */
	void MarkChunkedTargetsLoaded(const int32 InChunkId, TConstArrayView<FString> InLoadedChunkTargetPaths);

	/** Record which of the specified primary target's per-chunk paths yielded data, so sibling containers do not reload them. */
	void MarkChunkedTargetsLoaded(const FString& InPrimaryTargetPath, TConstArrayView<FString> InLoadedChunkTargetPaths);

	/**
	 * Record which per-chunk target paths yielded data, when neither the chunk nor the target is known up front.
	 *
	 * @note Prefer one of the keyed overloads: this one has to scan every declared (target, chunk) pair.
	 */
	void MarkChunkedTargetsLoaded(TConstArrayView<FString> InLoadedChunkTargetPaths);

private:
	/**
	 * Put a primary target path into the one spelling this registry keys on.
	 *
	 * Every map here is keyed on a target path supplied by a caller, and registration and unregistration can come
	 * from different producers - project config for the game's own targets, plugin descriptors for a GFP's. Two
	 * spellings of the same target would desync the forward and reverse maps and leave "already loaded" state
	 * alive across an unmount. Note this only normalizes the directory form, and deliberately does not make the
	 * path absolute: the derived per-chunk paths are handed to the loader, and pak mount points are relative.
	 */
	static FString NormalizeTargetPath(const FString& InPrimaryTargetPath);

	/** Build the "<PrimaryTargetPath>_locchunk<ChunkId>" path. */
	static void MakeChunkedTargetPath(FStringBuilderBase& OutChunkedTargetPath, FStringView InPrimaryTargetPath, const int32 InChunkId);

	/** Get the list of project localization targets that are configured for chunking. */
	static TArray<FString> GetLocalizationTargetsToChunk();

	/** Warn if the project configures localization targets for chunking but no primary LocMeta declared any chunk IDs. */
	void ValidateChunkRegistry();

	struct FRegisteredTarget
	{
		/** Cultures the primary LocMeta reports as compiled, ie, the LocRes files that should exist for each chunk */
		TArray<FString> CompiledCultures;
		/** Chunks the primary LocMeta declares this target is additionally split across */
		TArray<int32> DeclaredChunks;
		/** Chunks whose data has been loaded. */
		TArray<int32> LoadedChunks;
	};

	/**
	 * Check if target's data for the given chunk is present and complete enough to load
	 *
	 * A chunk's localization data can be split across subchunks that all report the same chunk index, so a target
	 * whose directory has arrived may still be missing cultures carried by a subchunk that has not mounted yet.
	 */
	static bool IsChunkedTargetDataAvailable(const FRegisteredTarget& InTarget, FStringView InChunkedTargetPath);

	/** Push this target's path for the given chunk to OutChunkedTargetPathsToLoad unless it is already loaded or not yet complete. */
	void AppendChunkedTargetPathIfAvailable(const FString& InPrimaryTargetPath, const FRegisteredTarget& InTarget, const int32 InChunkId, TArray<FString>& OutChunkedTargetPathsToLoad) const;

	/** Chunks that have been mounted and may carry chunked LocRes data */
	TSet<int32> MountedChunks;

	/** What each target declared in its primary LocMeta, plus what has been loaded for it */
	TMap<FString, FRegisteredTarget> RegisteredTargets;

	/** Reverse of RegisteredTargets' chunk lists, so a mounting chunk resolves to its targets without a scan */
	TMap<int32, TArray<FString>> ChunkIdToTargetPaths;

	/** Helper variable so that ValidateChunkRegistry only ever logs once. */
	bool bIsChunkTableInvalid = false;
};
