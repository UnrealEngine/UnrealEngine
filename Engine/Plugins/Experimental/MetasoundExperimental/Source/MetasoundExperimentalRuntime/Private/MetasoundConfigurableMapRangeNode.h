// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetasoundFrontendDocument.h"
#include "Templates/SharedPointer.h"
#include "UObject/Object.h"
#include "UObject/PropertyText.h"

#include "MetasoundConfigurableMapRangeNode.generated.h"

UCLASS()
class UMetasoundMapRangeOptionsHelper : public UObject
{
	GENERATED_BODY()

	// One option per supported In type.
	UFUNCTION()
	static TArray<FPropertyTextFName> GetDataTypeOptions();
};

// Configures the In/Out Value type and programmatically sets the range pin types.
USTRUCT()
struct FMetaSoundMapRangeNodeConfiguration : public FMetaSoundFrontendNodeConfiguration
{
	GENERATED_BODY()

	// Type of In and Out Value. The range pins match, except Audio uses Float.
	UPROPERTY(EditAnywhere, Category = General, meta = (GetOptions = "MetasoundMapRangeOptionsHelper.GetDataTypeOptions"))
	FName DataType = TEXT("Float");

	virtual TInstancedStruct<FMetasoundFrontendClassInterface> OverrideDefaultInterface(const FMetasoundFrontendClass& InNodeClass) const override;

	UE_EXPERIMENTAL_OVERRIDE(6.0, "Polymorphic converter configuration is under development")
	virtual bool TrySetConcreteInputDataType(const FName InDataType) override;

	UE_EXPERIMENTAL_OVERRIDE(6.0, "Polymorphic converter configuration is under development")
	virtual bool TrySetConcreteOutputDataType(const FName InDataType) override;

#if WITH_DEV_AUTOMATION_TESTS
	virtual TArray<TInstancedStruct<FMetaSoundFrontendNodeConfiguration>> CreateTestConfigurations(const FMetasoundFrontendClass& InNodeClass) const override;
#endif // WITH_DEV_AUTOMATION_TESTS

private:
	// In and Out Value always share DataType, so retyping either one is the same operation.
	bool TrySetDataType(const FName InDataType);
};
