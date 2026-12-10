// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MetasoundFrontendDocument.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "MetaSoundPolyTestNode.generated.h"

// Selects which type in the test polymorphic hierarchy 
UENUM()
enum class EMetaSoundPolyTestType : uint8
{
	Base,
	DerivedA,
	DerivedB
};

// Configuration for test node. 
USTRUCT()
struct FMetaSoundPolyTestNodeConfiguration : public FMetaSoundFrontendNodeConfiguration
{
	GENERATED_BODY()

	FMetaSoundPolyTestNodeConfiguration() = default;

	// Sets the type of the input/output vertices for the node.
	UPROPERTY(EditAnywhere, Category = General)
	EMetaSoundPolyTestType SelectedType = EMetaSoundPolyTestType::Base;

	virtual TInstancedStruct<FMetasoundFrontendClassInterface> OverrideDefaultInterface(const FMetasoundFrontendClass& InNodeClass) const override;

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	UE_EXPERIMENTAL_OVERRIDE(6.0, "Node configuration data type API is still under development")
	virtual FMetaSoundFrontendSettableDataTypes GetSettableVertexDataTypes(const FMetasoundFrontendClass& InClass,
		const FMetasoundFrontendNode& InNode, FName InVertexName, Metasound::EVertexDirection InDirection) const override;

protected:
	UE_EXPERIMENTAL_OVERRIDE(6.0, "Node configuration data type API is still under development")
	virtual bool ResolveVertexDataType(const FMetasoundFrontendClass& InClass, const FMetasoundFrontendNode& InNode,
		FName InVertexName, Metasound::EVertexDirection InDirection, FName InDataType,
		FMetaSoundFrontendVertexDataTypeResolution& OutResolution) const override;

	UE_EXPERIMENTAL_OVERRIDE(6.0, "Node configuration data type API is still under development")
	virtual bool ApplyVertexDataType(const FMetasoundFrontendClass& InClass, const FMetasoundFrontendNode& InNode,
		FName InVertexName, Metasound::EVertexDirection InDirection, const FMetaSoundFrontendVertexDataTypeResolution& InResolution) override;

public:
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
};

namespace Metasound::Test::PolyTestNode
{
	// Vertex and class identity shared with tests.
	extern const FName InputVertexName;
	extern const FName OutputVertexName;
	extern const FMetasoundFrontendClassName NodeClassName;

	// Registered MetaSound data type name for a given selection.
	FName GetDataTypeName(EMetaSoundPolyTestType InType);

	// Register PolyTestNode manually. Registering via macro would trigger automated
	// node test coverage which is undesired because this node will not pass the
	// tests. 
	bool RegisterTestNode();
	bool UnregisterTestNode();
}
