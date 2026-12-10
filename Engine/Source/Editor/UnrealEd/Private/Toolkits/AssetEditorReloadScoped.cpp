// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Toolkits/AssetEditorReloadScoped.h"
#include "Editor.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/PackageName.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/UObjectGlobals.h"

namespace UE::AssetEditorReloadScoped::Private
{
	bool bCloseAssetEditorsDuringReload = true;
}

static FAutoConsoleVariableRef CVarCloseAssetEditorsDuringReload(
	TEXT("AssetEditor.CloseAllDuringSourceControlReload"),
	UE::AssetEditorReloadScoped::Private::bCloseAssetEditorsDuringReload,
	TEXT("Close all asset editors before source control reloads packages (eg, when syncing or reverting) and reopen them afterwards, rather than closing, garbage collecting and reopening the affected ones for every reloaded package."),
	ECVF_Default
);

FAssetEditorReloadScoped::FAssetEditorReloadScoped()
{
	UAssetEditorSubsystem* AssetEditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
	if (!UE::AssetEditorReloadScoped::Private::bCloseAssetEditorsDuringReload || !AssetEditorSubsystem)
	{
		return;
	}

	TArray<UObject*> EditedAssets = AssetEditorSubsystem->GetAllEditedAssets();
	if (EditedAssets.IsEmpty())
	{
		return;
	}

	for (UObject* EditedAsset : EditedAssets)
	{
		// Objects in a world (the world itself, or eg, an actor's day sequence) are edited in the context of the level editor, often
		// without a standalone editor, so reopening them would open one (or load the map again). Leave those to HandlePackageReloaded.
		if (!EditedAsset->IsA<UWorld>() && !EditedAsset->GetTypedOuter<UWorld>())
		{
			AssetsToReopen.AddUnique(FSoftObjectPath(EditedAsset));

			// Editors can refuse to close (eg, with unapplied changes), in which case HandlePackageReloaded still handles them per package
			AssetEditorSubsystem->CloseAllEditorsForAsset(EditedAsset);
		}
	}

	if (AssetsToReopen.IsEmpty())
	{
		return;
	}

	// Closed editors leave objects pending GC that may still reference the assets about to be reloaded (see HandlePackageReloaded)
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
}

FAssetEditorReloadScoped::~FAssetEditorReloadScoped()
{
	UAssetEditorSubsystem* AssetEditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
	if (!AssetEditorSubsystem)
	{
		return;
	}

	for (const FSoftObjectPath& AssetPath : AssetsToReopen)
	{
		// Assets deleted by the source control operation are about to be unloaded, so don't reopen those
		UObject* Asset = AssetPath.ResolveObject();
		if (IsValid(Asset) && FPackageName::DoesPackageExist(AssetPath.GetLongPackageName()))
		{
			AssetEditorSubsystem->OpenEditorForAsset(Asset);
		}
	}
}
