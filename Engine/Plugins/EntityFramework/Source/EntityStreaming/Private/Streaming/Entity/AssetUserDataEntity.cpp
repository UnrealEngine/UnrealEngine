// Copyright Epic Games, Inc. All Rights Reserved.

#include "Streaming/Entity/AssetUserDataEntity.h"
#include "Streaming/Entity/EntityInitializerImmediate.h"
#include "Streaming/Entity/EntityInitializerIncremental.h"
#include "Streaming/EntityStreamingCellInstance.h"
#include "Entity.h"
#include "UObject/LinkerInstancingContext.h"
#include "UObject/UObjectHash.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AssetUserDataEntity)

UEntityStreamingAssetUserDataEntity::UEntityStreamingAssetUserDataEntity(const FObjectInitializer& ObjectInitializer)
: Super(ObjectInitializer)
{}

TUniquePtr<IEntityInitializer> UEntityStreamingAssetUserDataEntity::MakeEntityInitializer(const IEntityInitializer::FParams& InParams) const
{
	return MakeUnique<FEntityInitializerIncremental>(InParams, InParams.InitializeCell->LoadedEntities);
}

void UEntityStreamingAssetUserDataEntity::PopulateLoadedEntities(FStreamingCellInstance& Cell, const UPackage* LoadedPackage)
{
	ForEachObjectWithPackage(LoadedPackage,
		[&Cell](UObject* LoadedObject)
		{
			if (verse::entity* LoadedEntity = Cast<verse::entity>(LoadedObject))
			{
				Cell.LoadedEntities.Add(LoadedEntity);
			}
			return true;
		}, EGetObjectsFlags::None);
}
