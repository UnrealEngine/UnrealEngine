// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Set.h"
#include "Containers/UnrealString.h"

class FLocTextHelper;

/**
 * Merging of the previous manifest into the new one, for incremental gathers (-IncrementalGather)
 * An incremental gather first gathers again what changed (an external package that changed gathers its outer again, eg, its world, with all
 * its external packages), then completes the new manifest with the previous one: the previous text of the packages and files that the gather
 * steps still filter in, and that weren't gathered again, is kept, and the rest is dropped
 */
namespace UE::GatherText
{
	/** The package or file that a manifest context comes from */
	struct FContextOwner
	{
		enum class EType : uint8
		{
			/** The source location isn't one that a gather step writes */
			Unknown,
			/** An asset: Name is the long package name of the outermost object (eg, the world for an actor, whichever package the actor is saved in) */
			Package,
			/** A source, ini or Verse file: Name is its absolute path */
			File,
			/**
			 * A file path without a location, which may not be relative to the base path (eg, a string table imported from a file, which is
			 * relative to a content directory): Name is the path as written, as it can't be resolved
			 */
			UnresolvedFile,
		};

		EType Type = EType::Unknown;
		FString Name;
	};

	/**
	 * Get the package or file that a manifest context comes from, from its source location: an asset object path (eg,
	 * /Mount/Path/Package.Object:SubObject.Property, optionally followed by " [Script Bytecode]"), or a file path followed by a location: a line
	 * number (eg, Source/Module/Private/File.cpp(42)) or a range (eg, Content/File.verse(12,5,12,30), as Verse writes them). A file path without
	 * a location can't be resolved (see FContextOwner::EType::UnresolvedFile).
	 * @param InSourceBasePath The path that relative file paths are relative to (the GatheredSourceBasePath of the steps that gathered them).
	 */
	FContextOwner GetContextOwner(const FString& InSourceLocation, const FString& InSourceBasePath);

	/**
	 * The packages and files that the gather steps filtered in, and those they gathered again. MergePreviousManifest keeps the previous contexts
	 * of those filtered in that weren't gathered again, and drops the rest (gathered again, deleted, or out of the gather's scope).
	 * Note: Sets of FString compare case-insensitively.
	 */
	struct FPreviousManifestOwners
	{
		/** Long package names of the assets that the gather steps filtered in (before keeping only those that changed) */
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
		int32 NumKeptContexts = 0;
		int32 NumDroppedContexts = 0;
	};

	/**
	 * Complete the given manifest helper, which has the text that the gather steps gathered again, with the contexts of the previous manifest
	 * whose owner was filtered in and not gathered again (see FPreviousManifestOwners). An entry whose contexts are all dropped isn't added.
	 * The contexts whose file can't be resolved (eg, the rows of a string table imported from a file) are kept unless the new manifest has text
	 * from the same file (then it was gathered again in full), so their text may be stale until it's gathered again or the next full gather.
	 * The contexts whose source location isn't one that a gather step writes are kept, and logged as warnings.
	 * @param InPreviousManifestHelper The previous manifest (the caller loads it, and should check that it loads before gathering, so that it
	 *                                 can still gather the target in full if it doesn't).
	 * @param InSourceBasePath The path that relative file paths are relative to (see GetContextOwner).
	 */
	void MergePreviousManifest(const FLocTextHelper& InPreviousManifestHelper, const FString& InSourceBasePath, const FPreviousManifestOwners& InOwners, FLocTextHelper& InOutManifestHelper, FMergePreviousManifestStats& OutStats);
}
