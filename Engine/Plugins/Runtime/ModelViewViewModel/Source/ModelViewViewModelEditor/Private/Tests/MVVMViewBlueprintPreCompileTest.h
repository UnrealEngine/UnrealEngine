// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Blueprint/UserWidget.h"
#include "MVVMViewModelBase.h"

#include "MVVMViewBlueprintPreCompileTest.generated.h"


UCLASS(MinimalAPI, Transient, hidedropdown, Hidden)
class UMVVMViewBlueprintPreCompileTestViewModel : public UMVVMViewModelBase
{
	GENERATED_BODY()

public:
	void SetValue(int32 NewValue)
	{
		UE_MVVM_SET_PROPERTY_VALUE(Value, NewValue);
	}

	void SetOtherValue(int32 NewValue)
	{
		UE_MVVM_SET_PROPERTY_VALUE(OtherValue, NewValue);
	}

	UPROPERTY(BlueprintReadWrite, FieldNotify, Category = "MVVM")
	int32 Value = 0;

	UPROPERTY(BlueprintReadWrite, FieldNotify, Category = "MVVM")
	int32 OtherValue = 0;
};


UCLASS(MinimalAPI, Transient, hidedropdown, Hidden)
class UMVVMViewBlueprintPreCompileTestWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadWrite, Category = "MVVM")
	int32 Value = 0;
};
