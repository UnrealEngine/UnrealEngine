// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/UAFAssetData.h"

#include "UAFAssetDataTests.generated.h"

USTRUCT(meta=(Hidden))
struct FUAFGraphFactoryAsset_Test : public FUAFGraphFactoryAsset
{
	GENERATED_BODY()
public:
	int TestData = 0;
};

UCLASS()
class UUAFAssetDataTestObject : public UObject
{
	GENERATED_BODY()

public:
	int TestData = 0;
};

