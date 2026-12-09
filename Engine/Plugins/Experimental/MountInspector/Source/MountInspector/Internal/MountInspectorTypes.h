// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MountInspectorDefines.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Containers/Array.h"
#include "Containers/StringFwd.h"
#include "Containers/UnrealString.h"
#include "Misc/EnumClassFlags.h"
#include "Misc/Optional.h"
#include "Templates/Tuple.h"
#include "UObject/NameTypes.h"

#define UE_API MOUNTINSPECTOR_API

enum class EMountInspectorEntryState : uint8
{
	/** Reported by a provider but not found on disk. */
	Missing = 0,
	/** Exists on disk and is not mounted. */
	Unmounted,
	/** Mounted, according to a provider. This does not imply bOnDisk, because the disk scan skips some files such as .uondemandtoc. */
	Mounted,
	/** Mount is requested but is waiting for a valid encryption key to mount. */
	PendingEncryptionKey,
	/** Mount is requested but is waiting for a valid hostgroup. */
	PendingHostGroup,
	MountFailed,
};

UE_API const TCHAR* LexToString(EMountInspectorEntryState State);

enum class EMountInspectorFileType : uint8
{
	Pak = 0,
	Utoc,
	OnDemandToc,
	/** The editor optional segment, <Name>.o.utoc. Grouped with the container it belongs to, like the .uondemandtoc. */
	EditorOptionalUtoc,
	Num,
};

UE_API const TCHAR* LexToString(EMountInspectorFileType FileType);

struct FMountInspectorFileEntry
{
	/** Full, normalized path. */
	FString Path;
	EMountInspectorEntryState State = EMountInspectorEntryState::Missing;
	/** Set only from the disk scan. Provider records never change it. */
	bool bOnDisk = false;
	/** On-demand only. */
	FString MountId;
	int32 Order = INDEX_NONE;
	/** Display-only extras from the providers that reported the file. */
	TArray<TPair<FString, FString>> Details;
	/**
	 * The install bundle whose config FileRegex claims this file, NAME_None if none does. Like the bulk bundle source, the first
	 * bundle by Order that matches owns the file, so a file has at most one owner.
	 */
	FName OwningBundle;
	/**
	 * Set when a bundle's FileRegex matches this file but the subset that bundle selected does not. The file then has no owner,
	 * because like the bulk bundle source, no later bundle is tried.
	 */
	FName SubsetExcludedBundle;
};

/**
 * A .ucas or .sig file next to a container's .utoc or .pak. Companions get no column, and are only kept to check that the
 * same bundle supplies every file a mount needs.
 */
struct FMountInspectorCompanionFile
{
	/** Full, normalized path. */
	FString Path;
	FName OwningBundle;
	FName SubsetExcludedBundle;
	/** Belongs to the editor optional <Name>.o.utoc, so the .pak and .utoc don't need it to mount. */
	bool bEditorOptional = false;
};

/** Issues that can be found with install bundle configurations. */
enum class EMountInspectorBundleWarnings : uint8
{
	None			= 0,
	/** The .pak, .utoc, .ucas and .sig files don't all have the same owner, so installing one bundle doesn't give a mountable container. */
	SplitPair		= 1 << 0,
	/** Some files have an owning bundle and others have none. This can be intended, for example for a .uondemandtoc. */
	Partial			= 1 << 1,
	/** A bundle's FileRegex matches a file but the subset it selected excludes it. See FMountInspectorFileEntry::SubsetExcludedBundle. */
	SubsetExcluded	= 1 << 2,
};
ENUM_CLASS_FLAGS(EMountInspectorBundleWarnings);

UE_API const TCHAR* LexToString(EMountInspectorBundleWarnings Warning);

/** Appends the names of every flag set in Warnings, comma separated, or nothing if none are set. */
UE_API void AppendBundleWarnings(EMountInspectorBundleWarnings Warnings, FStringBuilderBase& OutText);

/** The .pak, .utoc and .uondemandtoc files that share a directory and base filename. */
struct FMountInspectorContainer
{
	/** Base filename without extension. */
	FString Name;
	/** Full, normalized directory. */
	FString Directory;
	TOptional<FMountInspectorFileEntry> Files[static_cast<uint8>(EMountInspectorFileType::Num)];
	/** Only found by the disk scan. */
	TArray<FMountInspectorCompanionFile, TInlineAllocator<2>> CompanionFiles;
	EMountInspectorBundleWarnings BundleWarnings = EMountInspectorBundleWarnings::None;

	const TOptional<FMountInspectorFileEntry>& GetFile(EMountInspectorFileType FileType) const
	{
		return Files[static_cast<uint8>(FileType)];
	}

	/** The pak order if there is a pak, otherwise the order of the first file that has one. INDEX_NONE if none do. */
	UE_API int32 GetOrder() const;

	UE_API bool IsAnyFileMounted() const;
};

/** Provider-level information kept for display and for MountInspector.Dump. */
struct FMountInspectorProviderInfo
{
	FName ProviderName;
	TArray<TPair<FString, FString>> Properties;
	int32 NumFiles = 0;
};

/** Mirrors EInstallBundleInstallState, so modules that read the snapshot don't need the InstallBundleManager module. */
enum class EMountInspectorBundleState : uint8
{
	/** The bundle is only known from config, or the bundle manager hasn't finished initializing. */
	Unknown = 0,
	NotInstalled,
	NeedsUpdate,
	UpToDate,
};

UE_API const TCHAR* LexToString(EMountInspectorBundleState State);

/** One file a bundle supplies. */
struct FMountInspectorBundleFileRef
{
	/** Index into FMountInspectorSnapshot::Containers. */
	int32 ContainerIndex = INDEX_NONE;
	EMountInspectorFileType FileType = EMountInspectorFileType::Pak;
};

struct FMountInspectorBundle
{
	FName Name;
	EMountInspectorBundleState State = EMountInspectorBundleState::Unknown;
	bool bMounted = false;
	bool bIoStoreOnDemand = false;
	/** Set while a request for the bundle is in flight. 0 to 1, download and install combined. */
	TOptional<float> Progress;
	/** The files this bundle owns, in container order. Usually not every file of a container, because FileRegex patterns can match by extension. */
	TArray<FMountInspectorBundleFileRef> Files;
};

/** How far the snapshot got with matching files to their install bundles. */
enum class EMountInspectorBundleOwnership : uint8
{
	/** No bundle manager, or it is the null interface. The game doesn't use install bundles. */
	NoBundleManager = 0,
	/** The bundle manager finished initializing and has no bundles. The game doesn't use install bundles. */
	NoBundles,
	/**  Waiting on the bundle manager to finish initializing. */
	WaitingForRules,
	/** Files are being matched in the background task */
	Matching,
	/** Every file is matched. A file with no OwningBundle is not in any bundle. */
	Known,
};

struct FMountInspectorSnapshot
{
	/** Sorted by name, then directory. */
	TArray<FMountInspectorContainer> Containers;
	TArray<FMountInspectorProviderInfo> Providers;
	/** Sorted by name. Empty when the game doesn't use install bundles. */
	TArray<FMountInspectorBundle> Bundles;
	/** Tracks where in the snapshot we are. */
	EMountInspectorBundleOwnership BundleOwnership = EMountInspectorBundleOwnership::NoBundleManager;
	/** Folders the last disk scan covered. Empty if the disk hasn't been scanned. */
	TArray<FString> ScannedFolders;
	/** FPlatformTime::Seconds() when the snapshot was built. */
	double TimeStamp = 0.0;

	/** False when the game doesn't use install bundles, so tools hide everything bundle related. True while the bundle manager is still initializing. */
	bool AreBundlesInUse() const
	{
		return BundleOwnership != EMountInspectorBundleOwnership::NoBundleManager && BundleOwnership != EMountInspectorBundleOwnership::NoBundles;
	}
};

#undef UE_API

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
