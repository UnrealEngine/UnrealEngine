// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/Tests/TestAssetSandbox.h"

#include "Editor.h"
#include "EditorValidatorSubsystem.h"
#include "Engine/Engine.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Subsystems/EditorAssetSubsystem.h"
#include "UObject/Package.h"

FTestAssetSandbox::FTestAssetSandbox(const TCHAR* MountPointName)
	: MountPoint(FString::Printf(TEXT("/%s/"), MountPointName))
{
	MountDir = FPaths::AutomationTransientDir() / MountPointName;
	IFileManager::Get().MakeDirectory(*MountDir, /*Tree=*/true);
	FPackageName::RegisterMountPoint(MountPoint, MountDir);
}

FTestAssetSandbox::~FTestAssetSandbox()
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

FString FTestAssetSandbox::Folder() const
{
	return MountPoint.LeftChop(1);
}

bool FTestAssetSandbox::SaveDirtyPackages() const
{
	// Validating on save ensures for packages under a mount no asset reference domain covers.
	FScopedDisableValidateOnSave DisableValidateOnSave;

	TArray<UPackage*> Dirty;
	FEditorFileUtils::GetDirtyWorldPackages(Dirty);
	FEditorFileUtils::GetDirtyContentPackages(Dirty);
	Dirty.RemoveAll([this](const UPackage* Package)
	{
		return !Package->GetName().StartsWith(MountPoint);
	});
	return UEditorLoadingAndSavingUtils::SavePackages(Dirty, /*bOnlyDirty=*/true);
}

FString FTestAssetSandbox::UniqueName(const TCHAR* Prefix)
{
	return FString::Printf(TEXT("%s_%s"), Prefix, *FGuid::NewGuid().ToString(EGuidFormats::Digits));
}
