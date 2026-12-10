// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditorShowObject.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "Kismet2/BlueprintGraphBridge.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/Class.h"
#include "UObject/SoftObjectPath.h"

namespace UE::Editor::Private
{
	/**
	 * The asset that a path names or is inside of, or an invalid FAssetData if the path is not in
	 * an asset.
	 */
	FAssetData FindAssetToShow(const IAssetRegistry& AssetRegistry,
		const FSoftObjectPath& ObjectPath)
	{
		FAssetData Data = AssetRegistry.GetAssetByObjectPath(ObjectPath.GetWithoutSubPath());
		// The registry also describes loaded objects that aren't assets, such as those in the
		// transient package.
		const UObject* LoadedAsset = Data.FastGetAsset(/*bLoad=*/false);
		return LoadedAsset && !LoadedAsset->IsAsset() ? FAssetData() : Data;
	}

	/**
	 * Finds, without loading anything, the Blueprint whose generated class or class default object
	 * a path names or is inside of. Both are named after the Blueprint, in its package, whether or
	 * not they are loaded.
	 * @return The Blueprint, or an invalid FAssetData if the path is not in a Blueprint's class or
	 * class default object.
	 */
	FAssetData FindBlueprintOfClass(IAssetRegistry& AssetRegistry,
		const FSoftObjectPath& ObjectPath)
	{
		FString BlueprintName = ObjectPath.GetAssetName();
		BlueprintName.RemoveFromStart(DEFAULT_OBJECT_PREFIX);
		if (!BlueprintName.RemoveFromEnd(TEXT("_C")))
		{
			return FAssetData();
		}
		const FTopLevelAssetPath BlueprintPath(ObjectPath.GetLongPackageFName(),
			FName(BlueprintName));
		// A renamed Blueprint's redirector has the Blueprint's old name, not its class's.
		const FSoftObjectPath RedirectedPath =
			AssetRegistry.GetRedirectedObjectPath(FSoftObjectPath(BlueprintPath, FString()));
		FAssetData Data = FindAssetToShow(AssetRegistry, RedirectedPath);
		return Data.IsInstanceOf<UBlueprint>() ? Data : FAssetData();
	}

	/** Whether a path is in a loaded native class or its class default object. */
	bool IsInNativeClass(const FSoftObjectPath& ObjectPath)
	{
		const UObject* Object = ObjectPath.GetWithoutSubPath().ResolveObject();
		const UClass* Class = Object && Object->HasAnyFlags(RF_ClassDefaultObject)
			? Object->GetClass()
			: Cast<UClass>(Object);
		// A cooked Blueprint's class has no Blueprint either, so the class flag is checked
		// rather than the Blueprint.
		return Class && Class->HasAnyClassFlags(CLASS_Native);
	}
}

namespace UE::Editor
{
	bool ShowObject(const FSoftObjectPath& LinkedPath, FString* OutFailureReason)
	{
		auto Fail = [OutFailureReason](FString&& Reason)
		{
			if (OutFailureReason)
			{
				*OutFailureReason = MoveTemp(Reason);
			}
			return false;
		};
		if (!GEditor)
		{
			return Fail(TEXT("Editor not found."));
		}
		IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
		// A path can name an asset that has since been renamed or moved.
		const FSoftObjectPath ObjectPath = AssetRegistry.GetRedirectedObjectPath(LinkedPath);
		FAssetData Data = Private::FindAssetToShow(AssetRegistry, ObjectPath);
		// A loaded generated class already resolved to its Blueprint above. A class default
		// object, an unloaded class, and what they own hold the Blueprint's defaults, which its
		// editor shows.
		bool bIsInBlueprintClass = false;
		if (!Data.IsValid())
		{
			Data = Private::FindBlueprintOfClass(AssetRegistry, ObjectPath);
			bIsInBlueprintClass = Data.IsValid();
		}
		if (!Data.IsValid())
		{
			if (Private::IsInNativeClass(ObjectPath))
			{
				return Fail(FString::Printf(
					TEXT("%s is part of a native class, which has no editor."),
					*ObjectPath.ToString()));
			}
			return Fail(FString::Printf(TEXT("Asset not found at path: %s"), *ObjectPath.ToString()));
		}
		const bool bHasSubobject = !ObjectPath.GetSubPathString().IsEmpty();
		const bool bShowsWholeAsset = bIsInBlueprintClass || !bHasSubobject;
		// Opening a map reloads the level without asking to save it, so a map is only revealed,
		// as is any other asset that isn't a Blueprint. A Blueprint opens its editor, as
		// double-clicking it in the Content Browser does.
		if (Data.IsInstanceOf<UWorld>() || (bShowsWholeAsset && !Data.IsInstanceOf<UBlueprint>()))
		{
			// Syncing from FAssetData does not load the asset.
			GEditor->SyncBrowserToObject(Data);
			return true;
		}
		// Loading the asset to open its editor also lets the subobject be resolved.
		UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
		UObject* Asset = Data.GetAsset();
		// Opening can be refused, for example for an asset that can't be edited, while its editor is already open.
		if (!Asset || (!AssetEditorSubsystem->OpenEditorForAsset(Asset) && !AssetEditorSubsystem->FindEditorForAsset(Asset, /*bFocusIfOpen=*/true)))
		{
			return Fail(FString::Printf(TEXT("Failed to open editor for asset: %s"),
				*Data.GetObjectPathString()));
		}
		if (!bHasSubobject)
		{
			return true;
		}
		// Loading the Blueprint loaded its class and default object too.
		const UObject* Subobject = ObjectPath.ResolveObject();
		if (!Subobject)
		{
			return Fail(FString::Printf(TEXT("Subobject not found, so only its asset is open: %s"),
				*ObjectPath.ToString()));
		}
		// Focuses a Blueprint graph or node, as a Find in Blueprints result does. Other assets ignore
		// it. What a class or default object owns is shown by the Blueprint's editor as a whole.
		if (!bIsInBlueprintClass)
		{
			GetBlueprintGraphBridge().BringKismetToFocusAttentionOnObject(Subobject);
		}
		return true;
	}
}
