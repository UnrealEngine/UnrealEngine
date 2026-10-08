// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

/* RAII base for tests needing a writable, mounted content root for fixture assets they create.
 * Mounts /MountPointName/ on the project's automation-transient dir so a toolset's
 * ValidateAssetPath/CreateAsset checks resolve to a writable location, and deletes the whole
 * mounted folder (via UEditorAssetSubsystem::DeleteDirectory, which re-resolves the directory's
 * contents at call time rather than holding a long-lived object list) on destruction. Nothing is
 * saved unless a test calls SaveDirtyPackages.
 *
 * Subclasses add their own domain-specific creation/import helpers; every fixture asset they
 * create must live under Folder() so this base's directory delete on destruction actually reaches
 * it. This base only owns the mount/cleanup lifecycle.
 */
class TOOLSETREGISTRYEDITOR_API FTestAssetSandbox
{
public:
	explicit FTestAssetSandbox(const TCHAR* MountPointName);
	virtual ~FTestAssetSandbox();

	FTestAssetSandbox(const FTestAssetSandbox&) = delete;
	FTestAssetSandbox& operator=(const FTestAssetSandbox&) = delete;

	/** Folder, under the mounted root, that fixture assets live in. */
	FString Folder() const;

	/**
	 * Saves the dirty packages under the mounted root, including external actor and folder packages,
	 * and no others. For fixtures that must exist on disk, e.g. a level another level instances.
	 * Validate-on-save is disabled for the duration, since no asset reference domain covers the mount.
	 */
	bool SaveDirtyPackages() const;

	/** A unique asset name so each fixture is isolated from the others. */
	static FString UniqueName(const TCHAR* Prefix);

private:
	FString MountPoint;
	FString MountDir;
};
