// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetasoundOperatorData.h"
#include "MetasoundFrontendDocument.h"

#include "MetasoundExampleWeightedSumNode.generated.h"

// This is a workaround because we cannot put a UFUNCTION on the NodeConfiguration
// because the node configuration is a USTRUCT and UFUNCTIONS are not allowed on 
// USTRUCTs. 
//
// In the future, this will be unnecessary since we will have a built-in NodeConfiguration
// for handling the sub-interface and variant options exposed via the FClassInterface.
// That implementation will likely utilize a details customization to provide the 
// options dropdown for variant type selection.
UCLASS()
class UMetaSoundExperimentalExampleWeightedSumNodeConfigurationOptions : public UObject
{
	GENERATED_BODY()
	
	public:

	UFUNCTION(CallInEditor)
	static TArray<FString> GetTypeOptions();
};

// In the future, this configuration should be not needed and will be replaced
// by a built-in node configuration that handles any node utilizing sub-interfaces
// or variants on a FClassInterface.
USTRUCT()
struct FMetaSoundExperimentalExampleWeightedSumNodeConfiguration : public FMetaSoundFrontendNodeConfiguration
{
	GENERATED_BODY()

	FMetaSoundExperimentalExampleWeightedSumNodeConfiguration();

	UPROPERTY(EditAnywhere, Category = General, meta=(GetOptions="MetasoundExperimentalRuntime.MetaSoundExperimentalExampleWeightedSumNodeCOnfigurationOptions.GetTypeOptions"))
	FName Type;

	UPROPERTY(EditAnywhere, Category = General, meta = (ClampMin = "1", ClampMax = "1000"))
	uint32 NumInputs;


	/* Get the current interface for the class based upon the node extension */
	virtual TInstancedStruct<FMetasoundFrontendClassInterface> OverrideDefaultInterface(const FMetasoundFrontendClass& InNodeClass) const;
};

