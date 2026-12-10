// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Set.h"
#include "Containers/UnrealString.h"

class FLocTextHelper;

/**
 * Merging of the previous manifest into the new one, for incremental gathers (-IncrementalGather)
 * An incremental gather first gathers again what changed (an external package that changed gathers its outer again, eg, its world, with all
 * its external packages), then completes the new manifest with the previous one: the previous text that a Site (package or file) still has,
 * as the previous localization record file records (see UE::GatherText::FTextSites), is kept, and the rest is dropped
 */
namespace UE::GatherText
{
	class FTextSites;

	/**
	 * The packages and files that the gather steps filtered in, and those they gathered again. MergePreviousManifest keeps the previous Sites
	 * that were filtered in and weren't gathered again, and drops the rest (gathered again, deleted, or out of the gather's scope).
	 * Note: Sets of FString compare case-insensitively.
	 */
	struct FPreviousManifestOwners
	{
		/** Long package names of the assets that the gather steps filtered in (before keeping only those that changed), and of their outermost packages */
		TSet<FString> FilteredPackages;

		/** Long package names of the assets gathered again (an external package that changed gathers its outer again, eg, its world) */
		TSet<FString> GatheredPackages;

		/** Absolute, normalized paths of the source, ini and Verse files that the gather steps filtered in (before keeping only those that changed) */
		TSet<FString> FilteredFiles;

		/** Absolute, normalized paths of the source, ini and Verse files gathered again */
		TSet<FString> GatheredFiles;
	};

	/** What MergePreviousManifest did */
	struct FMergePreviousManifestStats
	{
		int32 NumKeptSites = 0;
		int32 NumDroppedSites = 0;
		int32 NumKeptContexts = 0;
		int32 NumDroppedContexts = 0;
		/** Previous contexts that no previous Site has (eg, their source location isn't one that a gather step writes), which are kept */
		int32 NumContextsWithoutSite = 0;
	};

	/**
	 * Complete the given manifest helper, which has the text that the gather steps gathered again, with the contexts of the previous manifest
	 * that a kept previous Site has: a package or file Site that was filtered in and not gathered again (see FPreviousManifestOwners), so a text
	 * is kept as long as one of the packages and files that had it is unchanged, whichever one the previous manifest's source location names.
	 * The kept previous Sites are added to the given Sites, which have those of the text gathered again, so that they describe the merged manifest.
	 * An entry whose contexts are all dropped isn't added.
	 * The Sites whose file can't be resolved (eg, a string table imported from a file) are kept unless the text gathered again has the same file
	 * (then it was gathered again in full), so their text may be stale until it's gathered again or the next full gather.
	 * The contexts that no previous Site has are kept, and logged as warnings.
	 * @param InPreviousManifestHelper The previous manifest (the caller loads it, and should check that it loads before gathering, so that it
	 *                                 can still gather the target in full if it doesn't).
	 * @param InPreviousSites The previous Sites, from the localization record file (likewise loaded and checked by the caller).
	 * @param InSourceBasePath The path that relative file paths are relative to (the GatheredSourceBasePath of the steps that gathered them).
	 */
	void MergePreviousManifest(const FLocTextHelper& InPreviousManifestHelper, const FTextSites& InPreviousSites, const FString& InSourceBasePath, const FPreviousManifestOwners& InOwners,
		FLocTextHelper& InOutManifestHelper, FTextSites& InOutSites, FMergePreviousManifestStats& OutStats);
}
