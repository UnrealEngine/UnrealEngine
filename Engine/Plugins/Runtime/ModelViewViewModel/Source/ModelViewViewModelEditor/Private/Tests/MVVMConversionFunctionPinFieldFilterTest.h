// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MVVMViewModelBase.h"
#include "UObject/SoftObjectPtr.h"

#include "MVVMConversionFunctionPinFieldFilterTest.generated.h"

class UMaterialInterface;
class UTexture2D;

/** One FieldNotify property per type the conversion function pin filter has to accept or reject. */
UCLASS(MinimalAPI, Transient, hidedropdown, Hidden)
class UMVVMConversionFunctionPinFieldFilterTestViewModel : public UMVVMViewModelBase
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadWrite, FieldNotify, Category = "MVVM")
	int32 IntValue = 0;

	UPROPERTY(BlueprintReadWrite, FieldNotify, Category = "MVVM")
	float FloatValue = 0.0f;

	UPROPERTY(BlueprintReadWrite, FieldNotify, Category = "MVVM")
	FText TextValue;

	UPROPERTY(BlueprintReadWrite, FieldNotify, Category = "MVVM")
	TObjectPtr<UTexture2D> TextureValue;

	UPROPERTY(BlueprintReadWrite, FieldNotify, Category = "MVVM")
	TSoftObjectPtr<UTexture2D> SoftTextureValue;

	UPROPERTY(BlueprintReadWrite, FieldNotify, Category = "MVVM")
	TObjectPtr<UMaterialInterface> MaterialValue;

	UPROPERTY(BlueprintReadWrite, FieldNotify, Category = "MVVM")
	FString StringValue;

	UPROPERTY(BlueprintReadWrite, FieldNotify, Category = "MVVM")
	FVector2D Vector2DValue = FVector2D::ZeroVector;

	UPROPERTY(BlueprintReadWrite, FieldNotify, Category = "MVVM")
	TArray<int32> IntArrayValue;

	UPROPERTY(BlueprintReadWrite, FieldNotify, Category = "MVVM")
	TArray<TSoftObjectPtr<UTexture2D>> SoftTextureArrayValue;

	/** Not assignable itself, only a path to the compatible fields of its class. */
	UPROPERTY(BlueprintReadWrite, FieldNotify, Category = "MVVM")
	TObjectPtr<UMVVMConversionFunctionPinFieldFilterTestViewModel> ChildViewModel;
};
