// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MetasoundOperatorData.h"
#include "MetasoundFrontendDocument.h"

#include "MetasoundExampleNodeConfiguration.generated.h"

namespace Metasound::Experimental
{
	class FWidgetExampleOperatorData;
}

USTRUCT()
struct FMetaSoundExperimentalExampleNodeConfiguration : public FMetaSoundFrontendNodeConfiguration
{
	GENERATED_BODY()

	FMetaSoundExperimentalExampleNodeConfiguration();

	UPROPERTY(EditAnywhere, Category = General)
	FString String;

	UPROPERTY(EditAnywhere, Category = General, meta = (ClampMin = "1", ClampMax = "1000"))
	uint32 NumInputs;

	UPROPERTY(EditAnywhere, Category = General, meta = (ClampMin = "1", ClampMax = "1000"))
	uint32 NumOutputs;

	/* Get the current interface for the class based upon the node extension */
	virtual TInstancedStruct<FMetasoundFrontendClassInterface> OverrideDefaultInterface(const FMetasoundFrontendClass& InNodeClass) const override;

	/* Pass data down to the operator. */
	virtual TSharedPtr<const Metasound::IOperatorData> GetOperatorData() const override;

#if WITH_DEV_AUTOMATION_TESTS
	virtual TArray<TInstancedStruct<FMetaSoundFrontendNodeConfiguration>> CreateTestConfigurations(const FMetasoundFrontendClass& InNodeClass) const override;
#endif // WITH_DEV_AUTOMATION_TESTS
};

namespace Metasound::Experimental
{
	class FWidgetExampleOperatorData : public TOperatorData<FWidgetExampleOperatorData>
	{
	public:
		static const FLazyName OperatorDataTypeName;

		FWidgetExampleOperatorData(const float& InFloat)
			: MyFloat(InFloat)
		{
		}

		float MyFloat;
	};
}

USTRUCT()
struct FMetaSoundWidgetExampleNodeConfiguration : public FMetaSoundFrontendNodeConfiguration
{
	GENERATED_BODY()

	FMetaSoundWidgetExampleNodeConfiguration();

	UPROPERTY(EditAnywhere, Category = General)
	float MyFloat;

	TSharedPtr<const Metasound::IOperatorData> GetOperatorData() const override;

#if WITH_DEV_AUTOMATION_TESTS
	virtual TArray<TInstancedStruct<FMetaSoundFrontendNodeConfiguration>> CreateTestConfigurations(const FMetasoundFrontendClass& InNodeClass) const override;
#endif // WITH_DEV_AUTOMATION_TESTS

private:
	mutable TSharedPtr<Metasound::Experimental::FWidgetExampleOperatorData> OperatorData;
};
