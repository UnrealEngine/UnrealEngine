// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/ObjectPtr.h"

#include "MutableAssetUserData.generated.h"

class UAssetUserData;

USTRUCT(meta = (DisplayName = "Asset User Data", PinColor = "#949494"))
struct FMutableAssetUserData
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = AssetUserData)
	TObjectPtr<UAssetUserData> AssetUserData;
};