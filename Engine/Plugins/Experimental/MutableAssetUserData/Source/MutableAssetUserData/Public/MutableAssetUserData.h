// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/ObjectPtr.h"

#include "MutableAssetUserData.generated.h"

class UAssetUserData;

USTRUCT(BlueprintType, meta = (DisplayName = "Asset User Data", PinColor = "#949494"))
struct FMutableAssetUserData
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = AssetUserData)
	TObjectPtr<UAssetUserData> AssetUserData;
};