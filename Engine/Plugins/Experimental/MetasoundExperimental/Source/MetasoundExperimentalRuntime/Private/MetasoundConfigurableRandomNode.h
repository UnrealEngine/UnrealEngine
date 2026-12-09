// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MetasoundFrontendDocument.h"
#include "Templates/SharedPointer.h"
#include "UObject/Object.h"
#include "UObject/PropertyText.h"

#include "MetasoundConfigurableRandomNode.generated.h"

UCLASS()
class UMetasoundRandomOptionsHelper : public UObject
{
	GENERATED_BODY()

	// One option per supported Value type.
	UFUNCTION()
	static TArray<FPropertyTextFName> GetDataTypeOptions();
};

// Configures the Value type. Min and Max take the same type, except Bool, which has no range and so has neither pin.
USTRUCT()
struct FMetaSoundRandomNodeConfiguration : public FMetaSoundFrontendNodeConfiguration
{
	GENERATED_BODY()

	// Type of the generated Value, and of Min and Max where the type has a range.
	UPROPERTY(EditAnywhere, Category = General, meta = (GetOptions = "MetasoundRandomOptionsHelper.GetDataTypeOptions"))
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
