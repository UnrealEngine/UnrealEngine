// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityWorldMetaDataProvider.h"

#if WITH_EDITOR

#include "Engine/World.h"
#include "Entity.h"
#include "EntityMetaDataPackageScan.h"
#include "EntityWorldMetaData.h"

namespace UE::EntityMetaData
{
	bool FEntityWorldMetaDataProvider::ListExternalEntityFiles(TNotNull<const verse::entity*> Owner, TArray<UE::SceneGraphAPI::FExternalEntityFile>& OutFiles) const
	{
		// Through the outers: GetWorld is null once the entity is out of its scene
		const UWorld* World = Owner->GetTypedOuter<UWorld>();
		if (!UE::EntityMetaData::IsEnabled() || !World || World->WorldType != EWorldType::Editor)
		{
			return false;
		}

		const UEntityWorldMetaData* WorldMetaData = UEntityWorldMetaData::Get(World);
		if (!ensureMsgf(WorldMetaData, TEXT("No entity metadata for '%s': the external entities of %s are listed from the asset registry"), *World->GetName(), *Owner->GetPathName()))
		{
			return false;
		}

		// An entity without a record was never saved: no file below it
		const FEntityMetaDataStore& Store = WorldMetaData->GetStore();
		const FEntityMetaDataId OwnerId = Store.FindEntity(FSoftObjectPath(NotNullGet(Owner)));
		if (!Store.IsValid(OwnerId))
		{
			return true;
		}

		Store.ForEachChild(OwnerId, [&Store, &OutFiles](FEntityMetaDataId Child)
		{
			const FEntityRecord& Record = Store.GetRecord(Child);
			if (Record.bExternalPackage)
			{
				OutFiles.Add({ Store.GetPackageName(Child), Record.Name });
			}
		});

		if (const TArray<FName>* RemovalPackages = Store.FindRemovalPlaceholderPackages(OwnerId))
		{
			for (FName PackageName : *RemovalPackages)
			{
				OutFiles.Add({ PackageName, NAME_None, true });
			}
		}

		return true;
	}
}

#endif // WITH_EDITOR
