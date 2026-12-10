// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WorldPartition/WorldPartitionPackageHelper.h"
#include "UObject/Package.h"

#if WITH_EDITOR
#include "Engine/Level.h"
#include "Engine/LevelStreamingGCHelper.h"
#include "Engine/World.h"
#include "UObject/Linker.h"
#include "UObject/UObjectGlobalsInternal.h"
#include "UObject/UObjectHash.h"
#include "WorldPartition/ActorDescContainer.h"
#include "WorldPartition/ActorDescContainerInstance.h"
#include "WorldPartition/HLOD/HLODActor.h"
#include "WorldPartition/WorldPartitionActorDescInstance.h"
#include "WorldPartition/WorldPartitionLog.h"

void FWorldPartitionPackageHelper::UnloadPackage(UPackage* InPackage)
{
	TrashObject(InPackage);

	// World specific
	if (UWorld* PackageWorld = UWorld::FindWorldInPackage(InPackage))
	{
		PackageWorld->ClearFlags(RF_Standalone);

		if (PackageWorld->PersistentLevel)
		{
			// Manual cleanup of level since world was not initialized
			PackageWorld->PersistentLevel->CleanupLevel(/*bCleanupResources*/ true, /*bUnloadFromEditor*/true);

			if (PackageWorld->PersistentLevel->IsUsingExternalObjects())
			{
				ForEachObjectWithOuter(PackageWorld->PersistentLevel, [](UObject* InObject)
				{
					if (UPackage* ExternalPackage = InObject->GetExternalPackage())
					{
						TrashObject(ExternalPackage);
					}
				}, EGetObjectsFlags::IncludeNestedObjects);
			}
		}
	}
}

bool FWorldPartitionPackageHelper::DeleteLoadedExternalActor(const FWorldPartitionHandle& InActorHandle)
{
	check(InActorHandle.IsValid());

	FWorldPartitionReference ActorRef = InActorHandle.ToReference();
	AActor* Actor = ActorRef.GetActor();
	if (!Actor)
	{
		UE_LOGF(LogWorldPartition, Error, "DeleteLoadedExternalActor: failed to load actor '%ls'", *InActorHandle->GetActorName().ToString());
		return false;
	}

	const FGuid ActorGuid = Actor->GetActorGuid();
	const FString ActorPath = Actor->GetPathName();
	UActorDescContainerInstance* ContainerInstance = InActorHandle->GetContainerInstance();
	UPackage* ActorPackage = Actor->GetPackage();

	bool bDestroyed = false;
	if (UWorld* World = Actor->GetWorld())
	{
		ResetLoaders(Actor);
		bDestroyed = World->EditorDestroyActor(Actor, /*bShouldModifyLevel=*/false);
	}

	if (!bDestroyed)
	{
		UE_LOGF(LogWorldPartition, Error, "DeleteLoadedExternalActor: failed to destroy actor '%ls'", *ActorPath);
	}

	if (UActorDescContainer* Container = ContainerInstance ? ContainerInstance->GetContainer() : nullptr)
	{
		Container->RemoveActor(ActorGuid);
	}

	// Trash the other objects left in the actor package (e.g. HLOD build products such as baked textures and meshes):
	// clearing their flags allows them to be garbage collected, and trashing frees their name for a subsequent build.
	TArray<UObject*> ObjectsToTrash;
	ForEachObjectWithPackage(ActorPackage, [Actor, &ObjectsToTrash](UObject* Object)
	{
		if (Object != Actor)
		{
			ObjectsToTrash.Add(Object);
		}
		return true;
	}, EGetObjectsFlags::None);

	for (UObject* ObjectToTrash : ObjectsToTrash)
	{
		ObjectToTrash->ClearFlags(RF_Public | RF_Standalone);
		ObjectToTrash->SetFlags(RF_Transient);
		if (ObjectToTrash->GetExternalPackage())
		{
			ObjectToTrash->SetExternalPackage(nullptr);
		}
		TrashObject(ObjectToTrash);
	}

	// Detach the destroyed actor from its external package; this also leaves a UDeletedObjectPlaceholder behind
	// in the emptied package so the save flow can discover it and delete the actor file from disk.
	Actor->SetPackageExternal(/*bExternal*/false, /*bShouldDirty*/false);
	Actor->UObject::Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors);

	const bool bDescRemoved = !ContainerInstance || !ContainerInstance->GetActorDescInstance(ActorGuid);
	if (!bDescRemoved)
	{
		UE_LOGF(LogWorldPartition, Error, "DeleteLoadedExternalActor: actor descriptor of actor '%ls' was not removed (guid '%ls', container '%ls')", *ActorPath, *ActorGuid.ToString(), *ContainerInstance->GetContainerPackage().ToString());
	}

	return bDestroyed && bDescRemoved;
}

#endif