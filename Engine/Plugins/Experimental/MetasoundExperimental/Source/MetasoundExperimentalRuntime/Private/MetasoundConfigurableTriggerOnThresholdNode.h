// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetasoundFrontendDocument.h"
#include "Templates/SharedPointer.h"
#include "UObject/Object.h"
#include "UObject/PropertyText.h"

#include "MetasoundConfigurableTriggerOnThresholdNode.generated.h"

UCLASS()
class UMetasoundTriggerOnThresholdOptionsHelper : public UObject
{
	GENERATED_BODY()

	// One option per supported In type.
	UFUNCTION()
	static TArray<FPropertyTextFName> GetDataTypeOptions();
};

// Configures the Input type and programmatically sets the Threshold.
USTRUCT()
struct FMetaSoundTriggerOnThresholdNodeConfiguration : public FMetaSoundFrontendNodeConfiguration
{
	GENERATED_BODY()

	// Type of the input. Threshold matches, except Audio uses Float.
	UPROPERTY(EditAnywhere, Category = General, meta = (GetOptions = "MetasoundTriggerOnThresholdOptionsHelper.GetDataTypeOptions"))
	FName DataType = TEXT("Float");

	virtual TInstancedStruct<FMetasoundFrontendClassInterface> OverrideDefaultInterface(const FMetasoundFrontendClass& InNodeClass) const override;

	UE_EXPERIMENTAL_OVERRIDE(6.0, "Polymorphic converter configuration is under development")
	virtual bool TrySetConcreteInputDataType(const FName InDataType) override;

#if WITH_DEV_AUTOMATION_TESTS
	virtual TArray<TInstancedStruct<FMetaSoundFrontendNodeConfiguration>> CreateTestConfigurations(const FMetasoundFrontendClass& InNodeClass) const override;
#endif // WITH_DEV_AUTOMATION_TESTS
};
