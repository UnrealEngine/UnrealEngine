// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Engine/DataAsset.h"

#include "AssetToolsetTestFixtures.generated.h"

/**
 * Small DataAsset used as a generic fixture for AssetToolset's asset/folder lifecycle tests.
 * Reference is a hard object reference, used to exercise GetReferencers/GetDependencies and
 * redirector fixup with a real, saveable dependency between two assets.
 */
UCLASS(MinimalAPI)
class UAssetToolsetTestAsset : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadWrite, Category = "AssetToolsetTest")
	bool bFlag = false;

	UPROPERTY(BlueprintReadWrite, Category = "AssetToolsetTest")
	TObjectPtr<UAssetToolsetTestAsset> Reference;
};
