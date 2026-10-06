// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Editor.h"
#include "Engine/Engine.h"
#include "HAL/FileManager.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Subsystems/EditorAssetSubsystem.h"

/* RAII base for tests needing a writable, mounted content root for fixture assets they create.
 * Mounts /MountPointName/ on the project's automation-transient dir so a toolset's
 * ValidateAssetPath/CreateAsset checks resolve to a writable location, and deletes the whole
 * mounted folder (via UEditorAssetSubsystem::DeleteDirectory, which re-resolves the directory's
 * contents at call time rather than holding a long-lived object list) on destruction. Nothing is
 * ever saved, so cleanup acts on in-memory packages only.
 *
 * Subclasses add their own domain-specific creation/import helpers; every fixture asset they
 * create must live under Folder() so this base's directory delete on destruction actually reaches
 * it. This base only owns the mount/cleanup lifecycle.
 */
class FTestAssetSandbox
{
public:
	explicit FTestAssetSandbox(const TCHAR* MountPointName)
		: MountPoint(FString::Printf(TEXT("/%s/"), MountPointName))
	{
		MountDir = FPaths::AutomationTransientDir() / MountPointName;
		IFileManager::Get().MakeDirectory(*MountDir, /*Tree=*/true);
		FPackageName::RegisterMountPoint(MountPoint, MountDir);
	}

	virtual ~FTestAssetSandbox()
	{
		// Re-resolves the mounted folder's contents at call time (via IAssetRegistry::GetAssetsByPath
		// + LoadAssetFromData for each result, including in-memory/unsaved assets) rather than
		// deleting a long-held raw object list that GC could have invalidated out from under us.
		if (UEditorAssetSubsystem* Eas = GEditor ? GEditor->GetEditorSubsystem<UEditorAssetSubsystem>() : nullptr)
		{
			Eas->DeleteDirectory(MountPoint);
		}
		// Collect the deleted packages before the root goes away; unmounting with packages
		// still live under it makes later name resolution fail for the rest of the run.
		GEngine->ForceGarbageCollection(true);
		FPackageName::UnRegisterMountPoint(MountPoint, MountDir);
	}

	FTestAssetSandbox(const FTestAssetSandbox&) = delete;
	FTestAssetSandbox& operator=(const FTestAssetSandbox&) = delete;

	/** Folder, under the mounted root, that fixture assets live in. */
	FString Folder() const { return MountPoint.LeftChop(1); }

	/** A unique asset name so each fixture is isolated from the others. */
	static FString UniqueName(const TCHAR* Prefix)
	{
		return FString::Printf(TEXT("%s_%s"), Prefix, *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	}

private:
	FString MountPoint;
	FString MountDir;
};
