// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#if WITH_EDITOR

#include "AssetRegistry/AssetData.h"
#include "Async/SharedMutex.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Misc/Guid.h"
#include "UObject/Object.h"
#include "UObject/ObjectVersion.h"
#include "UObject/TopLevelAssetPath.h"

#include <atomic>

namespace UE::AssetRegistry
{

/**
 * First UE5 object version whose saves always write full class paths in registry tags.
 * Short-class-path upgraders and PackageMayNeedReflectionBasedTagFixup must gate on this version.
 */
inline constexpr EUnrealEngineObjectUE5Version ShortClassPathTagsFixedVersion = EUnrealEngineObjectUE5Version::FSOFTOBJECTPATH_REMOVE_ASSET_PATH_FNAMES;

/** Context handed to a Asset Registry tag upgrader. */
struct FTagUpgradeContext
{
	FTagUpgradeContext(
		UObject::FPostLoadAssetRegistryTagsContext& InTagsContext,
		TConstArrayView<FPackageCustomVersion> InSortedCustomVersions,
		FPackageFileVersion InFileVersionUE)
		: TagsContext(InTagsContext)
		, SortedCustomVersions(InSortedCustomVersions)
		, FileVersionUE(InFileVersionUE)
	{
	}

	/** The asset whose tags are being upgraded. */
	const FAssetData& GetAssetData() const { return TagsContext.GetAssetData(); }

	/** Queue a tag edit to be applied to the asset. An empty value removes the tag. */
	void AddTagToUpdate(const UObject::FAssetRegistryTag& Tag) { TagsContext.AddTagToUpdate(Tag); }

	/** UE file version the package was saved with. */
	FPackageFileVersion GetFileVersionUE() const { return FileVersionUE; }

	/**
	 * Returns the version recorded for the given custom-version GUID in the package, or INDEX_NONE
	 * if the package does not reference that custom version.
	 */
	COREUOBJECT_API int32 GetCustomVersion(const FGuid& Key) const;

	/** Access to the underlying post-load context (e.g. for CanCreateObjects/PostLoadCouldComplete). */
	UObject::FPostLoadAssetRegistryTagsContext& GetTagsContext() const { return TagsContext; }

private:
	UObject::FPostLoadAssetRegistryTagsContext& TagsContext;
	TConstArrayView<FPackageCustomVersion> SortedCustomVersions;
	FPackageFileVersion FileVersionUE;
};

using FTagUpgradeFn = void (*)(FTagUpgradeContext& Context);

/**
 * Runs the legacy AssetRegistry searchable-property fixup for a class, normalizing object/soft-object tag values from their old 
 * export-path formats. Reads the class's reflected properties and sparse class data. If sparse class data is required but not 
 * yet available off the game thread, Context.PostLoadCouldComplete() is set false so the caller can defer.
 */
COREUOBJECT_API void PostLoadAssetRegistrySearchableProperties(UClass* Class, UObject::FPostLoadAssetRegistryTagsContext& Context);

/** A searchable object or soft-object property in a legacy asset (i.e. PackageMayNeedReflectionBasedTagFixup() returns true) whose saved tag may need upgrading. */
struct FSearchablePropertyTagFixup
{
	FName PropertyName;
	/** For object properties this is the path of the property's class used to build the normalized export path. Null for soft-object properties. */
	FTopLevelAssetPath ObjectPropertyClassPath;
	bool bSoftObjectProperty = false;
};

/**
 * Tries to collect the searchable properties of Class (and of its sparse class data) whose tag values
 * PostLoadAssetRegistrySearchableProperties normalizes. Applying them with ApplySearchablePropertyTagFixups is equivalent to
 * PostLoadAssetRegistrySearchableProperties, but does not need the class, so it can run on any thread.
 * Returns false if the class has sparse class data that does not exist yet and !bCanCreateObjects.
 */
COREUOBJECT_API bool TryGetSearchablePropertyTagFixups(UClass* Class, bool bCanCreateObjects, TArray<FSearchablePropertyTagFixup>& OutFixups);

/** Normalizes the legacy tag values described by Fixups. */
COREUOBJECT_API void ApplySearchablePropertyTagFixups(TConstArrayView<FSearchablePropertyTagFixup> Fixups,
	UObject::FPostLoadAssetRegistryTagsContext& Context);

/**
* A tag upgrader for an exact class. Used to add/remove/update existing tag data on assets of a particular class when resaving the assets would be impractical. 
* Upgraders must be threadsafe and must not call back into the Asset Registry.
*/
struct FTagUpgrader
{
	/** Exact class path this upgrader applies to. */
	FTopLevelAssetPath ClassPath;

	/**
	 * Custom-version GUID used to decide whether the upgrader is still needed. When valid, the upgrader runs only if the package's
	 * version for this GUID is below RunIfVersionBelow (or the package does not reference the GUID). When invalid, the upgrader always runs.
	 */
	FGuid VersionGuid;

	/** See VersionGuid. Ignored when VersionGuid is invalid. */
	int32 RunIfVersionBelow = 0;

	/** The upgrader runs only for packages saved before this UE5 object version. Defaults to "just past the latest version" (i.e. always run). */
	EUnrealEngineObjectUE5Version RunForPackagesSavedBefore = EUnrealEngineObjectUE5Version::AUTOMATIC_VERSION_PLUS_ONE;

	/** The upgrade function. Must be non-null. */
	FTagUpgradeFn UpgradeFn = nullptr;

	/** Returns true if this upgrader should run for the package described by Context, i.e. none of its version gates have been satisfied */
	COREUOBJECT_API bool ShouldRunForPackage(const FTagUpgradeContext& Context) const;
};

/** Tag-fixup classification for a single asset class path. */
struct FTagFixupClassInfo
{
	/** Upgraders that apply to a class (including any upgraders that apply to ancestors). */
	TArray<FTagUpgrader> ClassUpgraders;

	/** The most-derived native class. Native classes are never garbage collected, so caching the raw pointer is safe. We only hold this within a gatherer Tick */
	UClass* NativeClass = nullptr;
};

/**
 * Process-global registry of Asset Registry tag upgraders, keyed by exact class path.
 * Types that need to fix up their saved tags can add an entry to this registry by calling FTagUpgraderRegsitery::Get()->Register anytime before the 
 * AssetRegistry starts processing gathered data. The registry will begin tag upgrading after EDelayedRegisterRunPhase::PreObjectSystemReady has completed,
 * so registering tag upgraders via FDelayedAutoRegisterHelper with EDelayedRegisterRunPhase::PreObjectSystemReady is recommended to avoid gathering data before
 * all upgraders have been registered.
 */
class FTagUpgraderRegistry
{
public:
	static COREUOBJECT_API FTagUpgraderRegistry& Get();

	/** Registers an upgrader. Identical upgraders will replace one another. */
	COREUOBJECT_API void Register(const FTagUpgrader& Upgrader);

	/** Appends the upgraders registered for exactly this class path (i.e. will not walk inheritance). */
	COREUOBJECT_API void FindForClass(FTopLevelAssetPath ClassPath, TArray<FTagUpgrader>& OutUpgraders) const;

	/** Returns true if any upgraders have been registered. */
	COREUOBJECT_API bool HasAnyUpgraders() const;

	/** Changes every time an upgrader is registered, so callers that cache the results of FindForClass know when to refresh them. */
	uint32 GetRegistrationGeneration() const
	{
		return RegistrationGeneration.load(std::memory_order_acquire);
	}

private:
	FTagUpgraderRegistry() = default;

	mutable UE::FSharedMutex Lock;
	TMap<FTopLevelAssetPath, TArray<FTagUpgrader>> UpgradersByClass;
	std::atomic<uint32> RegistrationGeneration{ 0 };
};

/** Returns true if a package saved at PackageFileVersionUE may still need reflection based class tag fixup. */
COREUOBJECT_API bool PackageMayNeedReflectionBasedTagFixup(FPackageFileVersion PackageFileVersionUE);

} // namespace UE::AssetRegistry

#endif // WITH_EDITOR
