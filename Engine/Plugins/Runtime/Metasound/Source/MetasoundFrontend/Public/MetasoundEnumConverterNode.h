// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundVertex.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/PropertyText.h"

#include "MetasoundEnumConverterNode.generated.h"

#define UE_API METASOUNDFRONTEND_API

namespace Metasound::EnumConversion
{
	// Vertex names shared by all three conversion nodes. Exposed because the update transform has
	// to re-key connections onto them - the old generated converters named their pins after the
	// data types instead ("Int32", "Enum:BiquadFilterType"), and connections reapply by name.
	UE_API FName GetInputVertexName();
	UE_API FName GetOutputVertexName();

	UE_API Metasound::Frontend::FNodeClassRegistryKey GetEnumToIntNodeClassKey();
	UE_API Metasound::Frontend::FNodeClassRegistryKey GetEnumToStringNodeClassKey();
	UE_API Metasound::Frontend::FNodeClassRegistryKey GetIntToEnumNodeClassKey();
}

/** Supplies the "Concrete Enum" dropdown on the Enum FromInt node: every data type in the
 *  registry that carries an IEnumDataTypeInterface.
 */
UCLASS(MinimalAPI)
class UMetasoundEnumOptionsHelper : public UObject
{
	GENERATED_BODY()
public:
	UFUNCTION()
	static UE_API TArray<FPropertyTextFName> GetCastingOptions();
};

/** Configuration for the Enum FromInt node. The node has no fixed output type: the concrete enum
 *  is picked per instance and drives both the output vertex type and the operator's factory.
 */
USTRUCT()
struct FMetasoundEnumConversion : public FMetaSoundFrontendNodeConfiguration
{
	GENERATED_BODY()

	FMetasoundEnumConversion() = default;

	/** Which enum type this node produces. Only enum types with selectable values are listed. */
	UPROPERTY(EditAnywhere, Category = General, DisplayName = "Enum", meta = (GetOptions = "MetasoundEnumOptionsHelper.GetCastingOptions"))
	FName EnumType;

	UE_API virtual TInstancedStruct<FMetasoundFrontendClassInterface> OverrideDefaultInterface(const FMetasoundFrontendClass& InNodeClass) const override;

	UE_EXPERIMENTAL_OVERRIDE(5.6, "Node operator data is still under development")
	UE_API virtual TSharedPtr<const Metasound::IOperatorData> GetOperatorData() const override;

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	/** Listed with every enum data type for the output vertex. Fixed for every other vertex. */
	UE_EXPERIMENTAL_OVERRIDE(6.0, "Node configuration data type API is still under development")
	UE_API virtual FMetaSoundFrontendSettableDataTypes GetSettableVertexDataTypes(const FMetasoundFrontendClass& InClass,
		const FMetasoundFrontendNode& InNode, FName InVertexName, Metasound::EVertexDirection InDirection) const override;

protected:
	UE_EXPERIMENTAL_OVERRIDE(6.0, "Node configuration data type API is still under development")
	UE_API virtual bool ApplyVertexDataType(const FMetasoundFrontendClass& InClass, const FMetasoundFrontendNode& InNode,
		FName InVertexName, Metasound::EVertexDirection InDirection, const FMetaSoundFrontendVertexDataTypeResolution& InResolution) override;

public:
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#if WITH_DEV_AUTOMATION_TESTS
	// Exercise the node once per registered enum rather than once unconfigured (which builds a no-op).
	UE_API virtual TArray<TInstancedStruct<FMetaSoundFrontendNodeConfiguration>> CreateTestConfigurations(const FMetasoundFrontendClass& InNodeClass) const override;
#endif // WITH_DEV_AUTOMATION_TESTS
};

#undef UE_API
