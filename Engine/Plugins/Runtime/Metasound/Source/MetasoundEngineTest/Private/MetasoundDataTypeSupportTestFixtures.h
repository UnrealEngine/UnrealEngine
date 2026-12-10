// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "MetasoundDynamicInterfaceNodeConfiguration.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundVertex.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "MetasoundDataTypeSupportTestFixtures.generated.h"

// These test nodes exercise the node class registry's class-level data type support lookup and the data-type-aware node search.
// The scoped registrars register the nodes only for their own lifetime. The node operators bind no vertex, so the automated node
// sweep would fail them.

/** Counts its class-level support answers, so a test can tell when the registry asks for them. */
USTRUCT()
struct FMetaSoundDataTypeSupportCountingTestNodeConfiguration : public FMetaSoundDynamicInterfaceNodeConfiguration
{
	GENERATED_BODY()

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	/** Counts the call, then answers as the dynamic configuration does. */
	UE_EXPERIMENTAL_OVERRIDE(6.0, "Node configuration data type API is still under development")
	virtual FMetaSoundFrontendSettableDataTypes GetSettableVertexDataTypes(const FMetasoundFrontendClass& InClass,
		const FMetasoundFrontendNode& InNode, FName InVertexName, Metasound::EVertexDirection InDirection) const override;
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
};

namespace Metasound::Test::DataTypeSupportFixtures
{
	enum class ETestNode : uint8
	{
		// An int32 input and an int32 output, and a dynamic configuration with no variant, so every vertex is Fixed.
		FixedOnly,

		// An int32 input and an int32 output, and no configuration.
		NoConfiguration,

		// An input and an output share a variant listing float and int32. Both use Value access.
		ValueAccessVariant,

		// An input and an output share a variant listing float and int32. The node uses the counting configuration.
		Counting,

		// One class key. FScopedReregisteredTestNode registers it with either a variant interface or a fixed interface, both with
		// a dynamic configuration.
		Reregistered
	};

	FMetasoundFrontendClassName GetClassName(ETestNode InNode);
	Frontend::FNodeClassRegistryKey GetRegistryKey(ETestNode InNode);

	/** Vertex names shared by the fixture nodes. */
	FVertexName GetInputName();
	FVertexName GetOutputName();

	/** The data types the variant fixture nodes list, in declaration order. */
	TArray<FName> GetVariantDataTypes();

	/** The number of class-level support answers the counting configuration has given since the last reset. */
	int32 GetNumCountedSupportAnswers();
	void ResetNumCountedSupportAnswers();

	/** Registers the FixedOnly, NoConfiguration, and ValueAccessVariant nodes on construction and unregisters them on destruction. */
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

	/** Registers the Counting node on construction. Unregisters it and resets the count on destruction. */
	class FScopedCountingTestNode
	{
	public:
		FScopedCountingTestNode();
		~FScopedCountingTestNode();

		FScopedCountingTestNode(const FScopedCountingTestNode&) = delete;
		FScopedCountingTestNode& operator=(const FScopedCountingTestNode&) = delete;

		bool IsRegistered() const;

	private:
		bool bIsRegistered = false;
	};

	/** Registers the Reregistered node's class key on construction and unregisters it on destruction.
	 * With bInHasVariant, the input and output share a variant listing float and int32. Otherwise both are fixed int32. */
	class FScopedReregisteredTestNode
	{
	public:
		explicit FScopedReregisteredTestNode(bool bInHasVariant);
		~FScopedReregisteredTestNode();

		FScopedReregisteredTestNode(const FScopedReregisteredTestNode&) = delete;
		FScopedReregisteredTestNode& operator=(const FScopedReregisteredTestNode&) = delete;

		bool IsRegistered() const;

	private:
		bool bHasVariant = false;
		bool bIsRegistered = false;
	};

	/** Registers a concrete enum data type on construction and unregisters it on destruction.
	 * Nothing registers the data type at startup. A test can register it after the registry has answered for classes listing enum data types. */
	class FScopedLateEnumDataType
	{
	public:
		FScopedLateEnumDataType();
		~FScopedLateEnumDataType();

		FScopedLateEnumDataType(const FScopedLateEnumDataType&) = delete;
		FScopedLateEnumDataType& operator=(const FScopedLateEnumDataType&) = delete;

		bool IsRegistered() const;

		/** Returns the enum's data type name. The name is valid whether or not the data type is registered. */
		static FName GetDataTypeName();

	private:
		bool bIsRegistered = false;
	};
} // namespace Metasound::Test::DataTypeSupportFixtures
