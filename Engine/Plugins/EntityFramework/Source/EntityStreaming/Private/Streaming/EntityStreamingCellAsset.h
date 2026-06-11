// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EntityStreamingCellAsset.generated.h"

UCLASS()
class UEntityStreamingCellAsset : public UObject
{
	GENERATED_UCLASS_BODY()

public:
	UPROPERTY()
	TArray<TObjectPtr<UObject>> Entities;
};
