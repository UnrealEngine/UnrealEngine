// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Delegates/IDelegateInstance.h"
#include "HAL/CriticalSection.h"

#include <atomic>

class IConsoleVariable;
class ISourceControlProvider;

/**
 * Determines whether a file is submittable, i.e. whether the 'Submit Files' dialog shows it.
 *
 * When RevisionControl.ChoosePackagesToCheckIn.EnableAllFiles is enabled:
 * - all files under the source control locations are submittable.
 * When disabled, this mirrors FEditorFileUtils::FindAllSubmittablePackageFiles, FindAllSubmittableConfigFiles and FindAllSubmittableProjectFiles:
 * - all packages under the content roots,
 * - the project config files.
 * - the project file 
 *
 * The roots are built on construction and refreshed on the game thread whenever the engine exits, the provider changes,
 * the custom projects change, or a content path gets mounted or dismounted.
 */
class FLoreSourceControlSubmittable
{
public:
	FLoreSourceControlSubmittable();
	~FLoreSourceControlSubmittable();

	/**
	 * Returns whether the 'Submit Files' dialog shows the given file. Safe to call from any thread.
	 * @param InFile An absolute path.
	 */
	bool IsFileSubmittable(const FString& InFile) const;

private:
	void OnEnginePreExit();
	void OnProviderChanged(ISourceControlProvider& InOldProvider, ISourceControlProvider& InNewProvider);
	void OnProjectsChanged();
	void OnContentPathChanged(const FString& InAssetPath, const FString& InContentPath);
	void OnCVarChanged(IConsoleVariable* InConsoleVariable);

	/** Refreshes for an engine event, which is expected on the game thread. */
	void RequestRefresh();

	/** Rebuilds the roots from the current engine state. Must run on the game thread. */
	void Refresh();

private:
	mutable FRWLock Lock;

	/** Guarded by Lock. */
	TArray<FString> PackageRoots;
	FString ProjectFile;
	FString ConfigDir;

	FDelegateHandle EnginePreExitHandle;
	FDelegateHandle ProviderChangedHandle;
	FDelegateHandle ProjectsChangedHandle;
	FDelegateHandle ContentPathMountedHandle;
	FDelegateHandle ContentPathDismountedHandle;
	FDelegateHandle CVarChangedHandle;

	std::atomic<bool> bAllFilesEnabled = false;
};
