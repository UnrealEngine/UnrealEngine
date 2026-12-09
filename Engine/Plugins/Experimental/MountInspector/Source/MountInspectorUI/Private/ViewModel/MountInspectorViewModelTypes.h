// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MountInspectorDefines.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "UObject/NameTypes.h"

struct FMountInspectorContainer;
struct FMountInspectorSnapshot;

/** What the user asked for, independent of the device and of the renderer that is drawing the panel. */
enum class EMountInspectorAction : uint8
{
	Up = 0,
	Down,
	PageUp,
	PageDown,
	/** Expands the selected bundle. */
	Expand,
	/** Collapses the selected bundle, or the bundle above the selected container. */
	Collapse,
	/** Changes the selected option in the options menu, or expands or collapses the selected bundle. */
	Activate,
	NextTab,
	PrevTab,
	CycleStateFilter,
	/** Includes a disk scan. */
	Refresh,
	OpenOptions,
	/** Cancels a pending action, closes a menu, or closes the panel when nothing else is open. */
	Cancel,
	/** On the Install Bundles tab, shows the selected container, or the containers of the unbundled group, on the Containers tab. */
	ShowInContainers,
};

enum class EMountInspectorStateFilter : uint8
{
	All = 0,
	/** At least one file is mounted. */
	Mounted,
	/** At least one file exists on disk and is not mounted. A container whose files are all missing is not included. */
	Unmounted,
	/** At least one file was reported by a provider but is not on disk. */
	Missing,
	/** At least one file is pending or failed to mount. */
	Problems,
	/** At least one file has no owning bundle. Matches nothing while files are still being matched to bundles. The bundle filters are last and only available while install bundles are in use. */
	NoBundle,
	/** The install bundle config gives the container at least one EMountInspectorBundleWarnings. */
	BundleWarnings,
	Num,
};

const TCHAR* LexToString(EMountInspectorStateFilter Filter);

namespace UE::MountInspector::Private
{

/** At least one file is pending or failed to mount. */
bool HasProblem(const FMountInspectorContainer& Container);

/** False for the bundle filters when the game doesn't use install bundles. */
bool IsStateFilterAvailable(const FMountInspectorSnapshot& Snapshot, EMountInspectorStateFilter StateFilter);

/** Snapshot is the one that holds Container. It decides whether bundle ownership is known yet. */
bool PassesStateFilter(const FMountInspectorSnapshot& Snapshot, const FMountInspectorContainer& Container, EMountInspectorStateFilter StateFilter);

/** One bit per EMountInspectorFileType that the container has and that no bundle owns. Companion files are not included. */
uint8 GetUnbundledFileTypeMask(const FMountInspectorContainer& Container);

/** Directory text for a row, relative to the root directory (the one that holds the Engine and game folders) unless bFullPaths. */
FString MakeDisplayDirectory(const FString& Directory, bool bFullPaths);

/**
 * True if a file of the container is one cause of its SplitPair warning: the mount needs the file, and its owner differs from
 * the owner of the first file the mount needs. bNeededForMount is true for the .pak, the .utoc and the companions that aren't
 * editor optional.
 */
bool IsSplitPairCause(const FMountInspectorContainer& Container, FName OwningBundle, bool bNeededForMount);

} // namespace UE::MountInspector::Private

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
