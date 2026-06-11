// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Streaming/EntityStreamingAssetUserData.h"
#include "AssetUserDataEntity.generated.h"

UCLASS()
class UEntityStreamingAssetUserDataEntity : public UEntityStreamingAssetUserData
{
	GENERATED_UCLASS_BODY()

public:
	virtual TUniquePtr<IEntityInitializer> MakeEntityInitializer(const IEntityInitializer::FParams& InParams) const override;
	virtual void PopulateLoadedEntities(FStreamingCellInstance& Cell, const UPackage* LoadedPackage) override;
};
