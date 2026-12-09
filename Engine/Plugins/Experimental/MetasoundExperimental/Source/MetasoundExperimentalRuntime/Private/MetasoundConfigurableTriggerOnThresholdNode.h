// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	UE_EXPERIMENTAL_OVERRIDE(6.0, "Node configuration data type API is still under development")
	virtual FMetaSoundFrontendSettableDataTypes GetSettableVertexDataTypes(const FMetasoundFrontendClass& InClass,
		const FMetasoundFrontendNode& InNode, FName InVertexName, Metasound::EVertexDirection InDirection) const override;

private:
	UE_EXPERIMENTAL_OVERRIDE(6.0, "Node configuration data type API is still under development")
	virtual bool ResolveVertexDataType(const FMetasoundFrontendClass& InClass, const FMetasoundFrontendNode& InNode,
		FName InVertexName, Metasound::EVertexDirection InDirection, FName InDataType,
		FMetaSoundFrontendVertexDataTypeResolution& OutResolution) const override;

	UE_EXPERIMENTAL_OVERRIDE(6.0, "Node configuration data type API is still under development")
	virtual bool ApplyVertexDataType(const FMetasoundFrontendClass& InClass, const FMetasoundFrontendNode& InNode,
		FName InVertexName, Metasound::EVertexDirection InDirection, const FMetaSoundFrontendVertexDataTypeResolution& InResolution) override;

public:
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#if WITH_DEV_AUTOMATION_TESTS
	virtual TArray<TInstancedStruct<FMetaSoundFrontendNodeConfiguration>> CreateTestConfigurations(const FMetasoundFrontendClass& InNodeClass) const override;
#endif // WITH_DEV_AUTOMATION_TESTS
};
