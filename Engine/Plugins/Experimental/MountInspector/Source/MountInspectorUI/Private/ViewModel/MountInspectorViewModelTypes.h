// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MountInspectorDefines.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

struct FMountInspectorContainer;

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
	Num,
};

const TCHAR* LexToString(EMountInspectorStateFilter Filter);

namespace UE::MountInspector::Private
{

/** At least one file is pending or failed to mount. */
bool HasProblem(const FMountInspectorContainer& Container);

bool PassesStateFilter(const FMountInspectorContainer& Container, EMountInspectorStateFilter StateFilter);

/** Directory text for a row, relative to the root directory (the one that holds the Engine and game folders) unless bFullPaths. */
FString MakeDisplayDirectory(const FString& Directory, bool bFullPaths);

} // namespace UE::MountInspector::Private

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
