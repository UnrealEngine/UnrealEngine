// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/TopLevelAssetPath.h"

#include "AssetPathConverterTest.generated.h"

USTRUCT(BlueprintType)
struct FAssetPathConverterTest
{
	GENERATED_BODY()

	UPROPERTY()
	FTopLevelAssetPath TestAssetPath;

	/**
	 * TestDocumentedAssetPathDesc
	 */
	UPROPERTY()
	FTopLevelAssetPath TestDocumentedAssetPath;

	UPROPERTY()
	TMap<FTopLevelAssetPath, int32> TestAssetPathKeys;

	UPROPERTY()
	TMap<FString, FTopLevelAssetPath> TestAssetPathValues;

	UPROPERTY()
	TArray<FTopLevelAssetPath> TestAssetPathArray;

	UPROPERTY()
	TSet<FTopLevelAssetPath> TestAssetPathSet;
};

UCLASS(BlueprintType)
class UAssetPathConverterTestObject : public UObject
{
	GENERATED_BODY()
public:
	UFUNCTION(BlueprintCallable, Category="AssetPathConverterTest")
	void TestAssetPathParam(FTopLevelAssetPath TestAssetPath) {}
};
