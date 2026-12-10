// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "MetasoundDynamicInterfaceNodeConfiguration.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundVertex.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "MetasoundNodeConfigDataTypeApiTestFixtures.generated.h"

// Test nodes for the node configuration data type API. FScopedTestNodes registers them only for its own lifetime. Their operators
// bind only the output, so the automated node sweep would fail them.

/** Configuration of the Any vertex test node. Its input and output share one data type, and it can be any registered data type. */
USTRUCT()
struct FMetaSoundAnyVertexTestNodeConfiguration : public FMetaSoundFrontendNodeConfiguration
{
	GENERATED_BODY()

	/** The data type of both vertices. NAME_None leaves them unset. */
	UPROPERTY()
	FName DataType;

	virtual TInstancedStruct<FMetasoundFrontendClassInterface> OverrideDefaultInterface(const FMetasoundFrontendClass& InNodeClass) const override;

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	/** Any, with unset allowed, for the input and the output, and Fixed for every other vertex. */
	UE_EXPERIMENTAL_OVERRIDE(6.0, "Node configuration data type API is still under development")
	virtual FMetaSoundFrontendSettableDataTypes GetSettableVertexDataTypes(const FMetasoundFrontendClass& InClass,
		const FMetasoundFrontendNode& InNode, FName InVertexName, Metasound::EVertexDirection InDirection) const override;

protected:
	/** Both vertices carry DataType, so the changes list both. */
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

namespace Metasound::Test::NodeConfigDataTypeApiFixtures
{
	enum class ETestNode : uint8
	{
		// An input and an output share one data type, and any registered data type can fill it.
		AnyVertex,

		// An input and an output share a variant of the abstract enum base and a concrete test enum. A concrete enum casts
		// to the base, so the node matches every enum through the base.
		EnumBaseVariant,

		// An input and an output share a variant of float and FTime.
		FloatTimeVariant,

		// A trigger input, plus an input and an output sharing a variant of float and int32. A new node starts with the variant
		// unset. The graph build omits an unset node like this one, and logs an Error if the trigger input is connected.
		UnsetVariant
	};

	/** Every fixture node, in declaration order. */
	TArray<ETestNode> GetTestNodes();

	FMetasoundFrontendClassName GetClassName(ETestNode InNode);
	Frontend::FNodeClassRegistryKey GetRegistryKey(ETestNode InNode);

	/** Vertex names shared by the fixture nodes. Every node has the input and the output, and only the unset variant node
	 * has the trigger input. */
	FVertexName GetInputName();
	FVertexName GetOutputName();
	FVertexName GetTriggerName();

	/** The data types a variant fixture node lists, in declaration order. Empty for the Any vertex node. */
	TArray<FName> GetVariantDataTypes(ETestNode InNode);

	/** The abstract enum base. An unconfigured enum conversion presents it. */
	FName GetEnumBaseDataTypeName();

	/** A concrete enum this module registers for the enum base variant node. */
	FName GetTestEnumDataTypeName();

	/** Registers every fixture node on construction and unregisters them on destruction. */
	class FScopedTestNodes
	{
	public:
		FScopedTestNodes();
		~FScopedTestNodes();

		FScopedTestNodes(const FScopedTestNodes&) = delete;
		FScopedTestNodes& operator=(const FScopedTestNodes&) = delete;

		/** True if every fixture node registered. */
		bool IsRegistered() const;

	private:
		bool bIsRegistered = false;
	};

	// The first unset input, else the first unset output, else null.
	inline const FMetasoundFrontendVertex* FindUnsetVertex(const FMetasoundFrontendNode& InNode)
	{
		auto IsUnset = [](const FMetasoundFrontendVertex& InVertex) { return InVertex.IsUnset(); };
		const FMetasoundFrontendVertex* UnsetInput = InNode.Interface.Inputs.FindByPredicate(IsUnset);
		return UnsetInput ? UnsetInput : InNode.Interface.Outputs.FindByPredicate(IsUnset);
	}
} // namespace Metasound::Test::NodeConfigDataTypeApiFixtures
