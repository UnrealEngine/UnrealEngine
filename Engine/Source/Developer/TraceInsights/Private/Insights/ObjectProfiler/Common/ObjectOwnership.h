// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/StringFwd.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"

/**
 * Pure helpers behind the UEFN "Hide External" filter: which snapshot objects belong to the open project, how they
 * split into the footer's memory buckets, the Show-only filter side effects and the banner choice. Kept free of
 * widget and asset registry state so the unit tests can run them outside simplified mode.
 */
namespace UE::Insights::ObjectProfiler::ObjectOwnership
{

/** Whether Insights.MemorySnapshot.UsePackageOwnership is on: ownership from each object's package mount point. */
bool IsPackageOwnershipEnabled();

/** The mount point name ownership is decided by: the first segment of a package path ("/MyPlugin/Maps/Island" -> "MyPlugin"). */
FStringView GetOwnershipMountName(FStringView PackagePath);

/** Whether a package only exists at runtime: /Engine/Transient, /Transient, /Temp or /Memory. */
bool IsRuntimeOnlyPackageName(FStringView PackagePath);

/**
 * Remembers the provider's ownership answer per mount point, so it is asked once per mount instead of once per package.
 * Relies on the provider deciding by mount point, as IAssetInfoProvider::IsAssetOwnedByCurrentProject implementations do.
 */
class FPackageOwnershipCache
{
public:
	/** @param AskProvider Called with PackagePath itself (a real package path, never the bare mount) the first time its mount is seen. */
	bool IsOwned(FStringView PackagePath, TFunctionRef<bool(FStringView PackagePath)> AskProvider);

	int32 GetNumMountsAsked() const { return OwnedByMount.Num(); }
	int32 GetNumMountsOwned() const;

private:
	TMap<FString, bool> OwnedByMount;
};

/** Which of its sizes an object adds to the footer, so the buckets add up to what the Assets view preset's All row adds. */
enum class ESummarySize : uint8
{
	/** Snapshots without total sizes (Quick): the preset shows every object, by its exclusive size. */
	Exclusive,
	/** Snapshots with total sizes (Detailed): the preset hides packages and sub-objects and shows top-level objects by their total. */
	TopLevelTotal,
};

/**
 * The bytes one object adds to its footer bucket.
 * @param bIsTopLevel Whether the object's outer is a package.
 */
uint64 GetSummaryBytes(ESummarySize SummarySize, bool bIsTopLevel, uint64 ExclusiveBytes, uint64 TotalBytes);

/** One snapshot object, indexed by object id. */
struct FObjectOwnershipInput
{
	static constexpr uint32 InvalidObjectId = uint32(-1);

	/** The converted (editor) package path for packages, empty for every other object. */
	FStringView PackagePath;
	/** What the object adds to its bucket, from GetSummaryBytes. */
	uint64 SummaryBytes = 0;
	uint32 OuterId = InvalidObjectId;
	bool bIsValid = false;
};

struct FObjectOwnershipResult
{
	/** Indexed by object id; false for invalid ids and for objects whose outer chain doesn't end at a package. */
	TArray<bool> IsOwned;

	int32 NumOwnedPackages = 0;
	int32 NumOwnedObjects = 0;
	int32 NumMountsAsked = 0;
	int32 NumMountsOwned = 0;

	/** Summary bytes of owned objects, of objects in runtime-only packages, and of everything else. */
	uint64 OwnedBytes = 0;
	uint64 RuntimeBytes = 0;
	uint64 OtherBytes = 0;
};

/**
 * Gives every object the ownership of the package at the root of its outer chain, and sums the objects' SummaryBytes per bucket.
 * @param AskProvider Called once per mount point with a package path from that mount.
 */
FObjectOwnershipResult ClassifyObjects(TConstArrayView<FObjectOwnershipInput> Objects, TFunctionRef<bool(FStringView PackagePath)> AskProvider);

/** Whether "Hide objects with No Referencing Actors" lets an object through regardless of its actors. Project objects have none when they are the editor's own world. */
bool IsExemptFromReferencingActorsFilter(bool bUsePackageOwnership, bool bIsOwnedByCurrentProject);

/** The filters the "Show only Persistent Level / Scene Graph" toggles turn off while they are on. */
struct FShowOnlyFilterFlags
{
	bool bHideObjectsExternalToProject = false;
	bool bHideObjectsWithZeroReferencingActors = false;
	bool bHideSubObjects = false;
};

/** The values saved when the first Show-only toggle was turned on. */
struct FSavedShowOnlyFilterFlags
{
	bool bIsSaved = false;
	bool bHideObjectsExternalToProject = false;
	bool bHideObjectsWithZeroReferencingActors = false;
};

/**
 * Applies the side effects of one Show-only toggle changing.
 * Turning a toggle on clears the flags, saving them first if no toggle was on. Turning the last one off restores the
 * saved values; a user change to either flag while a toggle is on is expected to be written into InOutSaved as well.
 * @param HideSubObjectsByPreset What the view preset wants for bHideSubObjects once the last toggle is off, when the user
 *        has no control of its own over it (simplified mode); the snapshot mode may have changed meanwhile. Unset keeps
 *        the current value.
 */
void ApplyShowOnlyTransition(bool bFilterTurnedOn, bool bWasAnyShowOnlyOn, bool bIsAnyShowOnlyOn, TOptional<bool> HideSubObjectsByPreset, FShowOnlyFilterFlags& InOutFlags, FSavedShowOnlyFilterFlags& InOutSaved);

enum class EObjectTableBanner : uint8
{
	/** Not one of the object table's own cases; use the base table banner. */
	Default,
	NoProjectObjects,
	ProjectObjectsFilteredOut,
	ExternalObjectsFilteredOut,
	NoSceneGraphObjects,
	NoPersistentLevelObjects,
	ReferencingActorsFilteredOut,
};

struct FBannerInputs
{
	bool bAllRowsFilteredOut = false;
	bool bUsePackageOwnership = false;
	bool bHideObjectsExternalToProject = false;
	bool bHideObjectsWithZeroReferencingActors = false;
	bool bShowOnlySceneGraphObjects = false;
	bool bShowOnlyPersistentLevelObjects = false;
	int32 NumOwnedObjects = 0;
};

/** Which banner explains an empty object table. */
EObjectTableBanner ChooseBanner(const FBannerInputs& Inputs);

/**
 * Maps a World Partition streaming cell's world to the world it was generated from:
 * /<Mount>/<Map>/_Generated_/<Cell>.<Map> -> /<Mount>/<Map>.<Map>.
 * Only a top-level object named like the map qualifies, so other generated packages (for example
 * /ToolsetRegistry/ToolsetManifestSeed/_Generated_/GameplayCaptureCore.ToolsetManifest) are left alone.
 */
bool TryGetStreamingCellSourceWorldPath(FStringView ObjectPath, FStringView ObjectName, FStringBuilderBase& OutSourceWorldPath);

/** The cell part of a streaming cell object path (<Cell> above), or empty. Doesn't validate: use it on paths TryGetStreamingCellSourceWorldPath accepts. */
FStringView GetStreamingCellName(FStringView ObjectPath);

} // namespace UE::Insights::ObjectProfiler::ObjectOwnership
