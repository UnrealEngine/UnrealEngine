// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "MetaSoundPolyTestNode.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundNodeInterface.h"
#include "MetasoundPrimitives.h"
#include "MetasoundVertex.h"
#include "StructUtils/InstancedStruct.h"

// Covers the drag-off action menu's class filter: which way round it tests castability, and whether it
// offers a class typed by its node configuration rather than by its registered interface.

namespace Metasound::Test::NodeOptionFilter
{
	FName GetPolyTypeName(const EMetaSoundPolyTestType InType)
	{
		return Metasound::Test::PolyTestNode::GetDataTypeName(InType);
	}

	Frontend::FNodeClassRegistryKey MakeNodeKey(const FMetasoundFrontendClassName& InClassName)
	{
		return Frontend::FNodeClassRegistryKey(EMetasoundFrontendClassType::External, InClassName, 1, 0);
	}

	// Sets the vertex data type on the class's default configuration and writes the configured interface to OutInterface.
	// Returns false if the class is not registered, has no configuration, or refuses the data type.
	bool TryGetClassInterfaceWithVertexDataType(const Frontend::FNodeClassRegistryKey& InClassKey, FName InVertexName, EVertexDirection InDirection,
		FName InDataType, FMetasoundFrontendClassInterface& OutInterface)
	{
		const Frontend::INodeClassRegistry& Registry = Frontend::INodeClassRegistry::GetChecked();
		FMetasoundFrontendClass RegisteredClass;
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration = Registry.CreateFrontendNodeConfiguration(InClassKey);
		if (!Configuration.IsValid() || !Registry.FindFrontendClassFromRegistered(InClassKey, RegisteredClass))
		{
			return false;
		}

		const FMetasoundFrontendNode Node(RegisteredClass, Configuration);
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		const TInstancedStruct<FMetasoundFrontendClassInterface> SetInterface =
			Configuration.GetMutable().TrySetVertexDataType(RegisteredClass, Node, InVertexName, InDirection, InDataType)
				? Configuration.GetMutable().OverrideDefaultInterface(RegisteredClass) : TInstancedStruct<FMetasoundFrontendClassInterface>();
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		if (!SetInterface.IsValid())
		{
			return false;
		}

		OutInterface = SetInterface.Get();
		return true;
	}

	FName GetPolyInputName()
	{
		return Metasound::Test::PolyTestNode::InputVertexName;
	}

	FName GetPolyOutputName()
	{
		return Metasound::Test::PolyTestNode::OutputVertexName;
	}
}

TEST_CLASS_WITH_TAGS(
	MetasoundNodeOptionFilterTests,
	"Audio.Metasound.Frontend.NodeOptionFilter",
	"[MustPass]")
{
	bool bTestNodeRegistered = false;

	BEFORE_EACH()
	{
		bTestNodeRegistered = Metasound::Test::PolyTestNode::RegisterTestNode();
	}

	AFTER_EACH()
	{
		Metasound::Test::PolyTestNode::UnregisterTestNode();
		bTestNodeRegistered = false;
	}

	TEST_METHOD(BindingRunsFromDerivedOutputToBaseInput)
	{
		using namespace Metasound::Test::NodeOptionFilter;

		constexpr EMetasoundFrontendVertexAccessType Reference = EMetasoundFrontendVertexAccessType::Reference;
		const FName Base = GetPolyTypeName(EMetaSoundPolyTestType::Base);
		const FName DerivedA = GetPolyTypeName(EMetaSoundPolyTestType::DerivedA);
		const FName DerivedB = GetPolyTypeName(EMetaSoundPolyTestType::DerivedB);

		ASSERT_THAT(IsTrue(FMetaSoundFrontendDocumentBuilder::CanConnectVertexTypes(DerivedA, Reference, Base, Reference),
			TEXT("a derived output binds to a base input")));
		ASSERT_THAT(IsFalse(FMetaSoundFrontendDocumentBuilder::CanConnectVertexTypes(Base, Reference, DerivedA, Reference),
			TEXT("a base output does not bind to a derived input")));
		ASSERT_THAT(IsFalse(FMetaSoundFrontendDocumentBuilder::CanConnectVertexTypes(DerivedA, Reference, DerivedB, Reference),
			TEXT("siblings do not bind")));
	}

	TEST_METHOD(ConfigurationRetypesEitherSideOfTheClass)
	{
		using namespace Metasound::Test::NodeOptionFilter;

		ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("PolyTestNode registered")));

		const FName DerivedB = GetPolyTypeName(EMetaSoundPolyTestType::DerivedB);
		const Metasound::Frontend::FNodeClassRegistryKey NodeKey = MakeNodeKey(Metasound::Test::PolyTestNode::NodeClassName);

		FMetasoundFrontendClassInterface ConfiguredInterface;
		ASSERT_THAT(IsTrue(TryGetClassInterfaceWithVertexDataType(NodeKey, GetPolyInputName(), Metasound::EVertexDirection::Input, DerivedB,
			ConfiguredInterface),
			TEXT("configuration accepts a concrete input type")));
		ASSERT_THAT(AreEqual(1, ConfiguredInterface.Inputs.Num()));
		ASSERT_THAT(AreEqual(DerivedB, ConfiguredInterface.Inputs[0].TypeName));

		ConfiguredInterface = FMetasoundFrontendClassInterface();
		ASSERT_THAT(IsTrue(TryGetClassInterfaceWithVertexDataType(NodeKey, GetPolyOutputName(), Metasound::EVertexDirection::Output, DerivedB,
			ConfiguredInterface),
			TEXT("configuration accepts a concrete output type")));
		ASSERT_THAT(AreEqual(1, ConfiguredInterface.Outputs.Num()));
		ASSERT_THAT(AreEqual(DerivedB, ConfiguredInterface.Outputs[0].TypeName));
	}

	TEST_METHOD(ConfigurationRefusesATypeItCannotCarry)
	{
		using namespace Metasound::Test::NodeOptionFilter;

		ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("PolyTestNode registered")));

		FMetasoundFrontendClassInterface ConfiguredInterface;
		ASSERT_THAT(IsFalse(TryGetClassInterfaceWithVertexDataType(
			MakeNodeKey(Metasound::Test::PolyTestNode::NodeClassName),
			GetPolyInputName(),
			Metasound::EVertexDirection::Input,
			Metasound::GetMetasoundDataTypeName<float>(),
			ConfiguredInterface), TEXT("a type outside the hierarchy is refused")));
	}

	TEST_METHOD(ClassWithoutAConfigurationIsRefused)
	{
		using namespace Metasound::Test::NodeOptionFilter;

		FMetasoundFrontendClassInterface ConfiguredInterface;
		ASSERT_THAT(IsFalse(TryGetClassInterfaceWithVertexDataType(
			MakeNodeKey(FMetasoundFrontendClassName { "Test", "NodeOptionFilterUnregistered", "" }),
			GetPolyInputName(),
			Metasound::EVertexDirection::Input,
			GetPolyTypeName(EMetaSoundPolyTestType::DerivedA),
			ConfiguredInterface), TEXT("an unregistered class offers no configuration")));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
