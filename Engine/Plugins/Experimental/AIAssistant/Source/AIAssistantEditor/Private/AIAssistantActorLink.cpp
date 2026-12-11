// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AIAssistantActorLink.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Editor.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "UObject/SoftObjectPath.h"

namespace UE::AIAssistant
{
	namespace
	{
		UWorld* GetEditorWorld()
		{
			return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		}

		FSoftObjectPath Redirect(const FSoftObjectPath& ObjectPath)
		{
			return IAssetRegistry::GetChecked().GetRedirectedObjectPath(ObjectPath);
		}

		// The names in a path's subobject, as in PersistentLevel and StaticMeshActor_3.
		TArray<FString> GetSubobjectNames(const FSoftObjectPath& Path)
		{
			TArray<FString> Names;
			Path.GetSubPathString().ParseIntoArray(Names, TEXT("."));
			return Names;
		}
	}

	AActor* FindLinkedActor(const FSoftObjectPath& ObjectPath)
	{
		const UWorld* World = GetEditorWorld();
		const FSoftObjectPath Path = Redirect(ObjectPath);
		if (!World || Path.GetSubPathString().IsEmpty())
		{
			return nullptr;
		}
		// A component's outer is its actor.
		UObject* Object = Path.ResolveObject();
		AActor* Actor = Object ? (Object->IsA<AActor>() ? CastChecked<AActor>(Object) : Object->GetTypedOuter<AActor>()) : nullptr;
		return IsValid(Actor) && Actor->GetWorld() == World ? Actor : nullptr;
	}

	bool NamesActorInLevel(const FSoftObjectPath& ObjectPath)
	{
		const FSoftObjectPath Path = Redirect(ObjectPath);
		// A path that stops at the level, such as L_Main.L_Main:PersistentLevel, names the level, not an actor.
		if (GetSubobjectNames(Path).Num() < 2)
		{
			return false;
		}
		// A loaded level can tell an actor from its other contents, such as its BSP model.
		if (const UObject* Object = Path.ResolveObject())
		{
			return Object->IsA<AActor>() || Object->GetTypedOuter<AActor>() != nullptr;
		}
		// The registry also describes a loaded map, such as an open level that was never saved.
		return IAssetRegistry::GetChecked().GetAssetByObjectPath(Path.GetWithoutSubPath()).IsInstanceOf<UWorld>();
	}

	FString GetActorTypeName(const AActor& Actor)
	{
		return Actor.GetClass()->GetDisplayNameText().ToString();
	}
}
