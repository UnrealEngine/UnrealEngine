// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MountInspectorDefines.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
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
};

/** The .pak, .utoc and .uondemandtoc files that share a directory and base filename. */
struct FMountInspectorContainer
{
	/** Base filename without extension. */
	FString Name;
	/** Full, normalized directory. */
	FString Directory;
	TOptional<FMountInspectorFileEntry> Files[static_cast<uint8>(EMountInspectorFileType::Num)];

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

struct FMountInspectorSnapshot
{
	/** Sorted by name, then directory. */
	TArray<FMountInspectorContainer> Containers;
	TArray<FMountInspectorProviderInfo> Providers;
	/** Sorted by name. Empty when there is no bundle manager, or when it is the null interface. */
	TArray<FMountInspectorBundle> Bundles;
	/** False when there is no bundle manager, or when it is the null interface. Tools hide their bundle views then. */
	bool bBundleManagerAvailable = false;
	/**
	 * True while some files are still being matched to bundles on a background task. Those files have no OwningBundle yet.
	 * FMountInspectorModel::UpdateBackgroundWork rebuilds the snapshot when the task finishes.
	 */
	bool bBundleOwnershipPending = false;
	/** Folders the last disk scan covered. Empty if the disk hasn't been scanned. */
	TArray<FString> ScannedFolders;
	/** FPlatformTime::Seconds() when the snapshot was built. */
	double TimeStamp = 0.0;
};

#undef UE_API

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
