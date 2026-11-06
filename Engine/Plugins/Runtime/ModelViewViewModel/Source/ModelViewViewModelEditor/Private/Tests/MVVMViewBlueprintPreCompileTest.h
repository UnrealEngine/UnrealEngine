// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Blueprint/UserWidget.h"
#include "MVVMViewModelBase.h"

#include "MVVMViewBlueprintPreCompileTest.generated.h"


UCLASS(MinimalAPI, Transient, hidedropdown, Hidden)
class UMVVMViewBlueprintPreCompileTestViewModel : public UMVVMViewModelBase
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadWrite, FieldNotify, Category = "MVVM")
	int32 Value = 0;
};


UCLASS(MinimalAPI, Transient, hidedropdown, Hidden)
class UMVVMViewBlueprintPreCompileTestWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadWrite, Category = "MVVM")
	int32 Value = 0;
};
