// Copyright Epic Games, Inc. All Rights Reserved.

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

	// Both vertices carry SelectedType, so either direction resolves to the same selection.
	UE_EXPERIMENTAL_OVERRIDE(6.0, "Polymorphic converter configuration is still under development")
	virtual bool TrySetConcreteInputDataType(const FName InDataType) override;

	UE_EXPERIMENTAL_OVERRIDE(6.0, "Polymorphic converter configuration is still under development")
	virtual bool TrySetConcreteOutputDataType(const FName InDataType) override;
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
