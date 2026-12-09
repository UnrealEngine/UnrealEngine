// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Blueprint/UserWidget.h"
#include "Blueprint/UserWidgetVariantResolver.h"
#include "WidgetAnalysisTestFixtures.generated.h"

/** Test-only concrete UUserWidget subclass (UUserWidget itself is abstract). Used to exercise the
 *  no-Blueprint-origin case, since it has a null ClassGeneratedBy. */
UCLASS(Hidden, hidedropdown)
class UWidgetStaticAnalysisTestNativeUserWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	/** Test-only call target for the "SomeObject.SomeFunction(SomeObject)" pattern, where one Get
	 *  node feeds both the call's self pin and an ordinary argument pin. Exercises write-detection
	 *  dedup keyed on (node, pin) rather than node alone. */
	UFUNCTION(BlueprintCallable, Category = "Test")
	void RegisterSelfReference(UWidgetStaticAnalysisTestNativeUserWidget* SelfReference) {}
};

/** Test-only IUserWidgetVariantResolver widget, used as the base class for variant-resolver
 *  detection tests. */
UCLASS(Hidden, hidedropdown)
class UWidgetPropertyTracerTestVariantBaseWidget : public UUserWidget, public IUserWidgetVariantResolver
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Test")
	FString Caption;
};

/** A variant substitute for UWidgetPropertyTracerTestVariantBaseWidget with a differing Caption class default. */
UCLASS(Hidden, hidedropdown)
class UWidgetPropertyTracerTestVariantAltWidget : public UWidgetPropertyTracerTestVariantBaseWidget
{
	GENERATED_BODY()

public:
	UWidgetPropertyTracerTestVariantAltWidget()
	{
		Caption = TEXT("AltCaption");
	}
};
