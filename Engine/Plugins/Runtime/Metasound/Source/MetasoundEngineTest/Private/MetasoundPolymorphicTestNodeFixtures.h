// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "MetasoundDynamicInterfaceNodeConfiguration.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundVertex.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "MetasoundPolymorphicTestNodeFixtures.generated.h"

// Test nodes whose configuration answers the polymorphic and listed support values over CAT data types. The scoped registrar
// registers them only for its own lifetime. Their operators bind no vertex, so the automated node sweep would fail them.

/** Stores one data type shared by the In input and the Out output. The node class picks the support answer. */
USTRUCT()
struct FMetaSoundPolymorphicTestNodeConfiguration : public FMetaSoundDynamicInterfaceNodeConfiguration
{
	GENERATED_BODY()

	UPROPERTY()
	FName DataType;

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

namespace Metasound::Test::PolymorphicTestNodeFixtures
{
	enum class ETestNode : uint8
	{
		PolymorphicCat,				// Polymorphic with the base "Cat"
		PolymorphicAmbisonics,			// Polymorphic with the base "Cat:Ambisonics"
		PolymorphicConcreteCat,		// PolymorphicConcrete with the base "Cat"
		PolymorphicConcreteAmbisonics,	// PolymorphicConcrete with the base "Cat:Ambisonics"
		ListedMonoAmbisonics,			// Listed: Cat:Mono1Dot0, Cat:AmbisonicsOrder1
		ListedMono					// Listed: Cat:Mono1Dot0
	};

	FMetasoundFrontendClassName GetClassName(ETestNode InNode);

	FVertexName GetInputName();
	FVertexName GetOutputName();

	/** Registers every test node on construction and unregisters them on destruction. */
	class FScopedTestNodes
	{
	public:
		FScopedTestNodes();
		~FScopedTestNodes();

		FScopedTestNodes(const FScopedTestNodes&) = delete;
		FScopedTestNodes& operator=(const FScopedTestNodes&) = delete;

		bool IsRegistered() const;

	private:
		bool bIsRegistered = false;
	};
} // namespace Metasound::Test::PolymorphicTestNodeFixtures
